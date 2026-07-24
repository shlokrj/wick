#include "rune/wal/log_record.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "rune/common/checksum.hpp"
#include "rune/error.hpp"
#include "rune/result.hpp"

namespace rune::wal {
namespace {

constexpr std::array<std::byte, 8> kWalMagic{
    std::byte{'R'}, std::byte{'U'}, std::byte{'N'}, std::byte{'E'},
    std::byte{'W'}, std::byte{'A'}, std::byte{'L'}, std::byte{0},
};
constexpr std::array<std::byte, 4> kRecordMagic{
    std::byte{'W'}, std::byte{'A'}, std::byte{'L'}, std::byte{'R'}};
constexpr std::size_t kChecksumOffset = 36;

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

std::uint16_t read_u16(std::span<const std::byte> input,
                       std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<std::uint16_t>(input[offset]) |
      static_cast<std::uint16_t>(
          std::to_integer<std::uint16_t>(input[offset + 1U]) << 8U));
}

std::uint32_t read_u32(std::span<const std::byte> input,
                       std::size_t offset) {
  std::uint32_t value = 0;
  for (unsigned int byte = 0; byte < 4U; ++byte) {
    value |= std::to_integer<std::uint32_t>(input[offset + byte])
             << (byte * 8U);
  }
  return value;
}

std::uint64_t read_u64(std::span<const std::byte> input,
                       std::size_t offset) {
  std::uint64_t value = 0;
  for (unsigned int byte = 0; byte < 8U; ++byte) {
    value |= std::to_integer<std::uint64_t>(input[offset + byte])
             << (byte * 8U);
  }
  return value;
}

bool is_mutation(LogRecordType type) {
  return type == LogRecordType::kInsert ||
         type == LogRecordType::kDelete;
}

std::string invalid_shape(LogRecordType type, std::size_t payload_bytes,
                          std::uint64_t transaction_id,
                          std::uint64_t mutation_sequence) {
  if (is_mutation(type)) {
    if (payload_bytes == 0 || transaction_id == 0 ||
        mutation_sequence == 0 || transaction_id != mutation_sequence) {
      return "WAL mutation record shape is invalid";
    }
    return {};
  }
  if (type == LogRecordType::kCommit) {
    if (payload_bytes != 0 || transaction_id == 0 ||
        mutation_sequence == 0 || transaction_id != mutation_sequence) {
      return "WAL commit record shape is invalid";
    }
    return {};
  }
  if (type == LogRecordType::kCheckpoint) {
    if (payload_bytes != 0 || transaction_id != 0) {
      return "WAL checkpoint record shape is invalid";
    }
    return {};
  }
  return "WAL record type is invalid";
}

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

}  // namespace

std::array<std::byte, kWalFileHeaderBytes> encode_wal_file_header() {
  std::vector<std::byte> header;
  header.reserve(kWalFileHeaderBytes);
  header.insert(header.end(), kWalMagic.begin(), kWalMagic.end());
  append_u16(header, kWalFormatVersion);
  append_u16(header, static_cast<std::uint16_t>(kWalFileHeaderBytes));
  append_u32(header, 0);

  std::array<std::byte, kWalFileHeaderBytes> result{};
  std::ranges::copy(header, result.begin());
  return result;
}

Status validate_wal_file_header(std::span<const std::byte> header) {
  if (header.size() != kWalFileHeaderBytes) {
    return Status::failure(corruption("WAL file header is truncated"));
  }
  if (!std::ranges::equal(header.first(kWalMagic.size()), kWalMagic)) {
    return Status::failure(corruption("WAL file magic is invalid"));
  }
  if (read_u16(header, 8) != kWalFormatVersion) {
    return Status::failure(corruption("WAL file version is unsupported"));
  }
  if (read_u16(header, 10) != kWalFileHeaderBytes) {
    return Status::failure(corruption("WAL file header size is invalid"));
  }
  if (read_u32(header, 12) != 0) {
    return Status::failure(
        corruption("WAL file reserved field is not zero"));
  }
  return Status::success();
}

Result<std::vector<std::byte>> encode_log_record(const LogRecord& record) {
  if (record.lsn == 0) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument,
         "WAL record LSN must be greater than zero"});
  }
  if (record.payload.size() > kMaxWalPayloadBytes) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument,
         "WAL record payload exceeds the storage limit"});
  }
  const std::string shape =
      invalid_shape(record.type, record.payload.size(),
                    record.transaction_id, record.mutation_sequence);
  if (!shape.empty()) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInvalidArgument, shape});
  }

  std::vector<std::byte> frame;
  frame.reserve(kWalRecordHeaderBytes + record.payload.size());
  frame.insert(frame.end(), kRecordMagic.begin(), kRecordMagic.end());
  append_u16(frame, kWalFormatVersion);
  frame.push_back(static_cast<std::byte>(record.type));
  frame.push_back(std::byte{0});
  append_u32(frame, static_cast<std::uint32_t>(record.payload.size()));
  append_u64(frame, record.lsn);
  append_u64(frame, record.transaction_id);
  append_u64(frame, record.mutation_sequence);

  std::vector<std::byte> checksum_input = frame;
  checksum_input.insert(checksum_input.end(), record.payload.begin(),
                        record.payload.end());
  append_u32(frame, crc32(checksum_input));
  frame.insert(frame.end(), record.payload.begin(), record.payload.end());
  return Result<std::vector<std::byte>>::success(std::move(frame));
}

Result<LogRecordHeader> decode_log_record_header(
    std::span<const std::byte> header) {
  if (header.size() != kWalRecordHeaderBytes) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record header is truncated"));
  }
  if (!std::ranges::equal(header.first(kRecordMagic.size()),
                          kRecordMagic)) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record magic is invalid"));
  }
  if (read_u16(header, 4) != kWalFormatVersion) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record version is unsupported"));
  }
  if (header[7] != std::byte{0}) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record flags are invalid"));
  }

  const auto type = static_cast<LogRecordType>(
      std::to_integer<std::uint8_t>(header[6]));
  const auto payload_bytes = read_u32(header, 8);
  const auto lsn = read_u64(header, 12);
  const auto transaction_id = read_u64(header, 20);
  const auto mutation_sequence = read_u64(header, 28);
  if (payload_bytes > kMaxWalPayloadBytes) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record payload exceeds the storage limit"));
  }
  if (lsn == 0) {
    return Result<LogRecordHeader>::failure(
        corruption("WAL record LSN must be greater than zero"));
  }
  const std::string shape =
      invalid_shape(type, payload_bytes, transaction_id, mutation_sequence);
  if (!shape.empty()) {
    return Result<LogRecordHeader>::failure(corruption(shape));
  }

  return Result<LogRecordHeader>::success({
      .type = type,
      .payload_bytes = payload_bytes,
      .checksum = read_u32(header, kChecksumOffset),
      .lsn = lsn,
      .transaction_id = transaction_id,
      .mutation_sequence = mutation_sequence,
  });
}

Result<LogRecord> decode_log_record(
    const LogRecordHeader& header, std::span<const std::byte> encoded_header,
    std::span<const std::byte> payload) {
  if (encoded_header.size() != kWalRecordHeaderBytes ||
      payload.size() != header.payload_bytes) {
    return Result<LogRecord>::failure(
        corruption("WAL record length does not match its header"));
  }

  std::vector<std::byte> checksum_input;
  checksum_input.reserve(kChecksumOffset + payload.size());
  checksum_input.insert(checksum_input.end(), encoded_header.begin(),
                        encoded_header.begin() +
                            static_cast<std::ptrdiff_t>(kChecksumOffset));
  checksum_input.insert(checksum_input.end(), payload.begin(), payload.end());
  if (crc32(checksum_input) != header.checksum) {
    return Result<LogRecord>::failure(
        corruption("WAL record checksum does not match"));
  }

  return Result<LogRecord>::success({
      .type = header.type,
      .lsn = header.lsn,
      .transaction_id = header.transaction_id,
      .mutation_sequence = header.mutation_sequence,
      .payload = std::vector<std::byte>(payload.begin(), payload.end()),
  });
}

}  // namespace rune::wal
