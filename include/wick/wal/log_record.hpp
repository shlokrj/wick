#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "wick/result.hpp"
#include "wick/storage/serializer.hpp"

namespace wick::wal {

inline constexpr std::uint16_t kWalFormatVersion = 1;
inline constexpr std::size_t kWalFileHeaderBytes = 16;
inline constexpr std::size_t kWalRecordHeaderBytes = 40;
inline constexpr std::size_t kMaxWalPayloadBytes =
    storage::kMutationFrameHeaderBytes + storage::kMaxMutationPayloadBytes;

enum class LogRecordType : std::uint8_t {
  kInsert = 1,
  kDelete = 2,
  kCommit = 3,
  kCheckpoint = 4,
};

struct LogRecord {
  LogRecordType type;
  std::uint64_t lsn;
  std::uint64_t transaction_id;
  std::uint64_t mutation_sequence;
  std::vector<std::byte> payload;
};

struct LogRecordHeader {
  LogRecordType type;
  std::uint32_t payload_bytes;
  std::uint32_t checksum;
  std::uint64_t lsn;
  std::uint64_t transaction_id;
  std::uint64_t mutation_sequence;
};

[[nodiscard]] std::array<std::byte, kWalFileHeaderBytes>
encode_wal_file_header();
[[nodiscard]] Status validate_wal_file_header(
    std::span<const std::byte> header);

[[nodiscard]] Result<std::vector<std::byte>> encode_log_record(
    const LogRecord& record);
[[nodiscard]] Result<LogRecordHeader> decode_log_record_header(
    std::span<const std::byte> header);
[[nodiscard]] Result<LogRecord> decode_log_record(
    const LogRecordHeader& header, std::span<const std::byte> encoded_header,
    std::span<const std::byte> payload);

}  // namespace wick::wal
