#include "rune/storage/serializer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/common/checksum.hpp"
#include "rune/error.hpp"
#include "rune/result.hpp"
#include "rune/vector/validation.hpp"

namespace rune::storage {
namespace {

constexpr std::array<std::byte, 8> kRecordsMagic{
    std::byte{'R'}, std::byte{'U'}, std::byte{'N'}, std::byte{'E'},
    std::byte{'R'}, std::byte{'E'}, std::byte{'C'}, std::byte{0},
};
constexpr std::array<std::byte, 4> kFrameMagic{
    std::byte{'R'}, std::byte{'E'}, std::byte{'C'}, std::byte{'D'}};
constexpr std::int64_t kMaxCreatedAtUnixMillis = 8'000'000'000'000;

static_assert(sizeof(float) == sizeof(std::uint32_t));
static_assert(std::numeric_limits<float>::is_iec559);

void append_u16(std::vector<std::byte>& output, std::uint16_t value) {
  output.push_back(static_cast<std::byte>(value & 0xFFU));
  output.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
}

void append_u32(std::vector<std::byte>& output, std::uint32_t value) {
  for (unsigned int shift = 0; shift < 32U; shift += 8U) {
    output.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
  }
}

void append_u64(std::vector<std::byte>& output, std::uint64_t value) {
  for (unsigned int shift = 0; shift < 64U; shift += 8U) {
    output.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
  }
}

std::uint16_t read_u16(std::span<const std::byte> input, std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<std::uint16_t>(input[offset]) |
      static_cast<std::uint16_t>(std::to_integer<std::uint16_t>(input[offset + 1]) << 8U));
}

std::uint32_t read_u32(std::span<const std::byte> input, std::size_t offset) {
  std::uint32_t value = 0;
  for (unsigned int byte = 0; byte < 4U; ++byte) {
    value |= std::to_integer<std::uint32_t>(input[offset + byte]) << (byte * 8U);
  }
  return value;
}

std::uint64_t read_u64(std::span<const std::byte> input, std::size_t offset) {
  std::uint64_t value = 0;
  for (unsigned int byte = 0; byte < 8U; ++byte) {
    value |= std::to_integer<std::uint64_t>(input[offset + byte]) << (byte * 8U);
  }
  return value;
}

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

Result<std::vector<std::byte>> encode_payload(const Mutation& mutation,
                                              const CollectionConfig& config) {
  if (mutation.external_id.empty() || mutation.external_id.size() > kMaxExternalIdBytes) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, "mutation record ID length is invalid"});
  }
  if (mutation.sequence == 0) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, "mutation sequence must be greater than zero"});
  }

  std::vector<std::byte> payload;
  const auto id_bytes = static_cast<std::uint32_t>(mutation.external_id.size());
  if (mutation.type == MutationType::kInsert) {
    const auto vector_status =
        vector::validate_vector(mutation.vector, config.dimensions, config.metric);
    if (!vector_status) {
      return Result<std::vector<std::byte>>::failure(vector_status.error());
    }
    const auto dimensions = static_cast<std::uint32_t>(mutation.vector.size());
    const auto created_at_millis =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            mutation.created_at.time_since_epoch())
            .count();
    if (created_at_millis < 0 || created_at_millis > kMaxCreatedAtUnixMillis) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kInvalidArgument,
           "mutation creation timestamp is outside the supported range"});
    }
    payload.reserve(16U + mutation.external_id.size() +
                    mutation.vector.size() * sizeof(float));
    append_u32(payload, id_bytes);
    append_u32(payload, dimensions);
    append_u64(payload, static_cast<std::uint64_t>(created_at_millis));
  } else if (mutation.type == MutationType::kDelete) {
    if (!mutation.vector.empty()) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kInvalidArgument, "delete mutation must not contain a vector"});
    }
    payload.reserve(4U + mutation.external_id.size());
    append_u32(payload, id_bytes);
  } else {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, "mutation type is invalid"});
  }

  for (const char character : mutation.external_id) {
    payload.push_back(static_cast<std::byte>(static_cast<unsigned char>(character)));
  }
  if (mutation.type == MutationType::kInsert) {
    for (const float value : mutation.vector) {
      append_u32(payload, std::bit_cast<std::uint32_t>(value));
    }
  }

  if (payload.size() > kMaxMutationPayloadBytes) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, "mutation payload exceeds the storage limit"});
  }
  return Result<std::vector<std::byte>>::success(std::move(payload));
}

}  // namespace

std::array<std::byte, kRecordsFileHeaderBytes> encode_records_file_header() {
  std::vector<std::byte> header;
  header.reserve(kRecordsFileHeaderBytes);
  header.insert(header.end(), kRecordsMagic.begin(), kRecordsMagic.end());
  append_u16(header, kRecordsFormatVersion);
  append_u16(header, static_cast<std::uint16_t>(kRecordsFileHeaderBytes));
  append_u32(header, 0U);

  std::array<std::byte, kRecordsFileHeaderBytes> result{};
  std::ranges::copy(header, result.begin());
  return result;
}

Status validate_records_file_header(std::span<const std::byte> header) {
  if (header.size() != kRecordsFileHeaderBytes) {
    return Status::failure(corruption("records file header is truncated"));
  }
  if (!std::ranges::equal(header.first(kRecordsMagic.size()), kRecordsMagic)) {
    return Status::failure(corruption("records file magic is invalid"));
  }
  if (read_u16(header, 8) != kRecordsFormatVersion) {
    return Status::failure(corruption("records file version is unsupported"));
  }
  if (read_u16(header, 10) != kRecordsFileHeaderBytes) {
    return Status::failure(corruption("records file header size is invalid"));
  }
  if (read_u32(header, 12) != 0U) {
    return Status::failure(corruption("records file reserved field is not zero"));
  }
  return Status::success();
}

Result<std::vector<std::byte>> encode_mutation_frame(const Mutation& mutation,
                                                     const CollectionConfig& config) {
  auto payload = encode_payload(mutation, config);
  if (!payload) {
    return Result<std::vector<std::byte>>::failure(payload.error());
  }

  std::vector<std::byte> frame;
  frame.reserve(kMutationFrameHeaderBytes + payload.value().size());
  frame.insert(frame.end(), kFrameMagic.begin(), kFrameMagic.end());
  append_u16(frame, kRecordsFormatVersion);
  frame.push_back(static_cast<std::byte>(mutation.type));
  frame.push_back(std::byte{0});
  append_u32(frame, static_cast<std::uint32_t>(payload.value().size()));
  append_u32(frame, crc32(payload.value()));
  append_u64(frame, mutation.sequence);
  frame.insert(frame.end(), payload.value().begin(), payload.value().end());
  return Result<std::vector<std::byte>>::success(std::move(frame));
}

Result<MutationFrameHeader> decode_mutation_frame_header(
    std::span<const std::byte> header) {
  if (header.size() != kMutationFrameHeaderBytes) {
    return Result<MutationFrameHeader>::failure(corruption("mutation frame header is truncated"));
  }
  if (!std::ranges::equal(header.first(kFrameMagic.size()), kFrameMagic)) {
    return Result<MutationFrameHeader>::failure(corruption("mutation frame magic is invalid"));
  }
  if (read_u16(header, 4) != kRecordsFormatVersion) {
    return Result<MutationFrameHeader>::failure(
        corruption("mutation frame version is unsupported"));
  }

  const auto type = static_cast<MutationType>(std::to_integer<std::uint8_t>(header[6]));
  if (type != MutationType::kInsert && type != MutationType::kDelete) {
    return Result<MutationFrameHeader>::failure(corruption("mutation frame type is invalid"));
  }
  if (header[7] != std::byte{0}) {
    return Result<MutationFrameHeader>::failure(corruption("mutation frame flags are invalid"));
  }

  const auto payload_bytes = read_u32(header, 8);
  if (payload_bytes > kMaxMutationPayloadBytes) {
    return Result<MutationFrameHeader>::failure(
        corruption("mutation frame payload length exceeds the storage limit"));
  }
  const auto sequence = read_u64(header, 16);
  if (sequence == 0) {
    return Result<MutationFrameHeader>::failure(
        corruption("mutation frame sequence must be greater than zero"));
  }

  return Result<MutationFrameHeader>::success({
      .type = type,
      .payload_bytes = payload_bytes,
      .payload_checksum = read_u32(header, 12),
      .sequence = sequence,
  });
}

Result<Mutation> decode_mutation_payload(const MutationFrameHeader& header,
                                         std::span<const std::byte> payload,
                                         const CollectionConfig& config) {
  if (payload.size() != header.payload_bytes) {
    return Result<Mutation>::failure(corruption("mutation payload length does not match header"));
  }
  if (crc32(payload) != header.payload_checksum) {
    return Result<Mutation>::failure(corruption("mutation payload checksum does not match"));
  }
  if (payload.size() < sizeof(std::uint32_t)) {
    return Result<Mutation>::failure(corruption("mutation payload is too short"));
  }

  const auto id_bytes = read_u32(payload, 0);
  if (id_bytes == 0 || id_bytes > kMaxExternalIdBytes) {
    return Result<Mutation>::failure(corruption("mutation record ID length is invalid"));
  }

  std::size_t id_offset = sizeof(std::uint32_t);
  std::size_t vector_offset = 0;
  if (header.type == MutationType::kInsert) {
    constexpr std::size_t kInsertFixedBytes =
        2U * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    if (payload.size() < kInsertFixedBytes) {
      return Result<Mutation>::failure(corruption("insert mutation payload is too short"));
    }
    const auto dimensions = read_u32(payload, sizeof(std::uint32_t));
    if (dimensions != config.dimensions) {
      return Result<Mutation>::failure(
          corruption("insert mutation dimensions do not match the manifest"));
    }
    id_offset = kInsertFixedBytes;
    vector_offset = id_offset + id_bytes;
    const auto vector_bytes = static_cast<std::size_t>(dimensions) * sizeof(float);
    if (vector_offset > payload.size() || payload.size() - vector_offset != vector_bytes) {
      return Result<Mutation>::failure(corruption("insert mutation payload shape is invalid"));
    }
  } else if (payload.size() != sizeof(std::uint32_t) + id_bytes) {
    return Result<Mutation>::failure(corruption("delete mutation payload shape is invalid"));
  }

  if (id_offset > payload.size() || payload.size() - id_offset < id_bytes) {
    return Result<Mutation>::failure(corruption("mutation record ID exceeds payload"));
  }
  std::string external_id;
  external_id.reserve(id_bytes);
  for (std::size_t index = 0; index < id_bytes; ++index) {
    external_id.push_back(static_cast<char>(
        std::to_integer<unsigned char>(payload[id_offset + index])));
  }

  std::vector<float> vector;
  std::chrono::system_clock::time_point created_at{};
  if (header.type == MutationType::kInsert) {
    const auto created_at_millis_raw =
        read_u64(payload, 2U * sizeof(std::uint32_t));
    if (created_at_millis_raw >
        static_cast<std::uint64_t>(kMaxCreatedAtUnixMillis)) {
      return Result<Mutation>::failure(
          corruption("insert mutation creation timestamp is outside the supported range"));
    }
    const auto created_at_millis =
        static_cast<std::int64_t>(created_at_millis_raw);
    created_at = std::chrono::system_clock::time_point{
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::milliseconds(created_at_millis))};
    vector.reserve(config.dimensions);
    for (std::size_t index = 0; index < config.dimensions; ++index) {
      const auto bits = read_u32(payload, vector_offset + index * sizeof(float));
      vector.push_back(std::bit_cast<float>(bits));
    }
    const auto vector_status =
        vector::validate_vector(vector, config.dimensions, config.metric);
    if (!vector_status) {
      return Result<Mutation>::failure(
          corruption("insert mutation contains an invalid vector: " +
                     vector_status.error().message));
    }
  }

  return Result<Mutation>::success({
      .type = header.type,
      .external_id = std::move(external_id),
      .vector = std::move(vector),
      .sequence = header.sequence,
      .created_at = created_at,
  });
}

}  // namespace rune::storage
