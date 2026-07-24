#include "rune/storage/serializer.hpp"

#include <nlohmann/json.hpp>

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
#include <type_traits>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/common/checksum.hpp"
#include "rune/error.hpp"
#include "rune/metadata.hpp"
#include "rune/result.hpp"
#include "rune/vector/validation.hpp"

namespace rune::storage {
namespace {

using Json = nlohmann::json;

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

Json scalar_json(const MetadataScalar& scalar) {
  return std::visit(
      [](const auto& item) -> Json {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Item, std::monostate>) {
          return nullptr;
        } else {
          return item;
        }
      },
      scalar);
}

Json metadata_value_json(const MetadataValue& value) {
  if (const auto* array = std::get_if<MetadataArray>(&value)) {
    Json result = Json::array();
    for (const auto& element : *array) {
      result.push_back(scalar_json(element));
    }
    return result;
  }
  return std::visit(
      [](const auto& item) -> Json {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Item, std::monostate>) {
          return nullptr;
        } else if constexpr (std::is_same_v<Item, MetadataArray>) {
          return Json::array();
        } else {
          return item;
        }
      },
      value);
}

std::string encode_metadata_json(const Metadata& metadata) {
  Json object = Json::object();
  for (const auto& [key, value] : metadata) {
    object[key] = metadata_value_json(value);
  }
  return object.dump();
}

Result<MetadataScalar> decode_metadata_scalar(const Json& value) {
  try {
    if (value.is_null()) {
      return Result<MetadataScalar>::success(std::monostate{});
    }
    if (value.is_boolean()) {
      return Result<MetadataScalar>::success(value.get<bool>());
    }
    if (value.is_number_unsigned()) {
      const auto number = value.get<std::uint64_t>();
      if (number > static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max())) {
        return Result<MetadataScalar>::failure(
            corruption("metadata integer exceeds int64 range"));
      }
      return Result<MetadataScalar>::success(
          static_cast<std::int64_t>(number));
    }
    if (value.is_number_integer()) {
      return Result<MetadataScalar>::success(value.get<std::int64_t>());
    }
    if (value.is_number_float()) {
      return Result<MetadataScalar>::success(value.get<double>());
    }
    if (value.is_string()) {
      return Result<MetadataScalar>::success(value.get<std::string>());
    }
  } catch (const Json::exception&) {
    return Result<MetadataScalar>::failure(
        corruption("metadata scalar is out of range"));
  }
  return Result<MetadataScalar>::failure(
      corruption("metadata contains a non-primitive value"));
}

Result<Metadata> decode_metadata_json(std::span<const std::byte> bytes) {
  if (bytes.empty()) {
    return Result<Metadata>::failure(
        corruption("record metadata JSON is empty"));
  }
  const std::string text(reinterpret_cast<const char*>(bytes.data()),
                         bytes.size());
  Json object = Json::parse(text, nullptr, false);
  if (object.is_discarded() || !object.is_object()) {
    return Result<Metadata>::failure(
        corruption("record metadata is not a valid JSON object"));
  }

  Metadata metadata;
  for (const auto& [key, value] : object.items()) {
    if (value.is_array()) {
      MetadataArray array;
      array.reserve(value.size());
      for (const auto& element : value) {
        auto scalar = decode_metadata_scalar(element);
        if (!scalar) {
          return Result<Metadata>::failure(scalar.error());
        }
        array.push_back(std::move(scalar).value());
      }
      metadata.emplace(key, std::move(array));
      continue;
    }
    auto scalar = decode_metadata_scalar(value);
    if (!scalar) {
      return Result<Metadata>::failure(scalar.error());
    }
    std::visit(
        [&metadata, &key](auto&& item) {
          metadata.emplace(key, std::forward<decltype(item)>(item));
        },
        std::move(scalar).value());
  }

  const auto validation = validate_metadata(metadata);
  if (!validation) {
    return Result<Metadata>::failure(
        corruption("record metadata is invalid: " +
                   validation.error().message));
  }
  return Result<Metadata>::success(std::move(metadata));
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
    const auto metadata_status = validate_metadata(mutation.metadata);
    if (!metadata_status) {
      return Result<std::vector<std::byte>>::failure(
          metadata_status.error());
    }
    const std::string metadata = encode_metadata_json(mutation.metadata);
    if (metadata.size() > std::numeric_limits<std::uint32_t>::max()) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kInvalidMetadata,
           "encoded metadata exceeds the storage limit"});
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
    payload.reserve(20U + mutation.external_id.size() +
                    mutation.vector.size() * sizeof(float) + metadata.size());
    append_u32(payload, id_bytes);
    append_u32(payload, dimensions);
    append_u64(payload, static_cast<std::uint64_t>(created_at_millis));
    append_u32(payload, static_cast<std::uint32_t>(metadata.size()));
    for (const char character : mutation.external_id) {
      payload.push_back(
          static_cast<std::byte>(static_cast<unsigned char>(character)));
    }
    for (const float value : mutation.vector) {
      append_u32(payload, std::bit_cast<std::uint32_t>(value));
    }
    for (const char character : metadata) {
      payload.push_back(
          static_cast<std::byte>(static_cast<unsigned char>(character)));
    }
  } else if (mutation.type == MutationType::kDelete) {
    if (!mutation.vector.empty()) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kInvalidArgument, "delete mutation must not contain a vector"});
    }
    payload.reserve(4U + mutation.external_id.size());
    append_u32(payload, id_bytes);
    for (const char character : mutation.external_id) {
      payload.push_back(
          static_cast<std::byte>(static_cast<unsigned char>(character)));
    }
  } else {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, "mutation type is invalid"});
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
  append_u16(header, kRecordsFileFormatVersion);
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
  if (read_u16(header, 8) != kRecordsFileFormatVersion) {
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
  append_u16(frame, kMutationFrameFormatVersion);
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
  const auto format_version = read_u16(header, 4);
  if (format_version != kLegacyMutationFrameFormatVersion &&
      format_version != kMutationFrameFormatVersion) {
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
      .format_version = format_version,
      .type = type,
      .payload_bytes = payload_bytes,
      .payload_checksum = read_u32(header, 12),
      .sequence = sequence,
  });
}

Result<Mutation> decode_mutation_payload(const MutationFrameHeader& header,
                                         std::span<const std::byte> payload,
                                         const CollectionConfig& config) {
  if (header.format_version != kLegacyMutationFrameFormatVersion &&
      header.format_version != kMutationFrameFormatVersion) {
    return Result<Mutation>::failure(
        corruption("mutation payload version is unsupported"));
  }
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
  std::size_t metadata_offset = 0;
  std::size_t metadata_bytes = 0;
  if (header.type == MutationType::kInsert) {
    constexpr std::size_t kLegacyInsertFixedBytes =
        2U * sizeof(std::uint32_t) + sizeof(std::uint64_t);
    constexpr std::size_t kInsertFixedBytes =
        kLegacyInsertFixedBytes + sizeof(std::uint32_t);
    const auto fixed_bytes =
        header.format_version == kLegacyMutationFrameFormatVersion
            ? kLegacyInsertFixedBytes
            : kInsertFixedBytes;
    if (payload.size() < fixed_bytes) {
      return Result<Mutation>::failure(corruption("insert mutation payload is too short"));
    }
    const auto dimensions = read_u32(payload, sizeof(std::uint32_t));
    if (dimensions != config.dimensions) {
      return Result<Mutation>::failure(
          corruption("insert mutation dimensions do not match the manifest"));
    }
    if (header.format_version == kMutationFrameFormatVersion) {
      metadata_bytes = read_u32(payload, kLegacyInsertFixedBytes);
    }
    id_offset = fixed_bytes;
    vector_offset = id_offset + id_bytes;
    const auto vector_bytes = static_cast<std::size_t>(dimensions) * sizeof(float);
    if (vector_offset > payload.size() ||
        vector_bytes > payload.size() - vector_offset) {
      return Result<Mutation>::failure(corruption("insert mutation payload shape is invalid"));
    }
    metadata_offset = vector_offset + vector_bytes;
    if (payload.size() - metadata_offset != metadata_bytes) {
      return Result<Mutation>::failure(
          corruption("insert mutation metadata length is invalid"));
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
  Metadata metadata;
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
    if (header.format_version == kMutationFrameFormatVersion) {
      auto decoded_metadata =
          decode_metadata_json(payload.subspan(metadata_offset, metadata_bytes));
      if (!decoded_metadata) {
        return Result<Mutation>::failure(decoded_metadata.error());
      }
      metadata = std::move(decoded_metadata).value();
    }
  }

  return Result<Mutation>::success({
      .type = header.type,
      .external_id = std::move(external_id),
      .vector = std::move(vector),
      .sequence = header.sequence,
      .created_at = created_at,
      .metadata = std::move(metadata),
  });
}

}  // namespace rune::storage
