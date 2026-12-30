#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "wick/error.hpp"
#include "wick/wal/log_record.hpp"

namespace {

using wick::ErrorCode;
using wick::wal::LogRecord;
using wick::wal::LogRecordType;

TEST(WalLogRecordTest, EncodesAndValidatesFileHeader) {
  const auto header = wick::wal::encode_wal_file_header();

  EXPECT_TRUE(wick::wal::validate_wal_file_header(header));
  EXPECT_EQ(header.size(), wick::wal::kWalFileHeaderBytes);
}

TEST(WalLogRecordTest, RejectsMalformedFileHeader) {
  auto header = wick::wal::encode_wal_file_header();
  header[0] = std::byte{'X'};

  const auto status = wick::wal::validate_wal_file_header(header);

  ASSERT_FALSE(status);
  EXPECT_EQ(status.error().code, ErrorCode::kCorruptionDetected);
}

TEST(WalLogRecordTest, RoundTripsMutationCommitAndCheckpointRecords) {
  const std::vector<LogRecord> records{
      {
          .type = LogRecordType::kInsert,
          .lsn = 41,
          .transaction_id = 9,
          .mutation_sequence = 9,
          .payload = {std::byte{'R'}, std::byte{'E'}, std::byte{'C'}},
      },
      {
          .type = LogRecordType::kCommit,
          .lsn = 42,
          .transaction_id = 9,
          .mutation_sequence = 9,
          .payload = {},
      },
      {
          .type = LogRecordType::kCheckpoint,
          .lsn = 43,
          .transaction_id = 0,
          .mutation_sequence = 9,
          .payload = {},
      },
  };

  for (const auto& record : records) {
    auto encoded = wick::wal::encode_log_record(record);
    ASSERT_TRUE(encoded);
    const auto encoded_span = std::span(encoded.value());
    auto header = wick::wal::decode_log_record_header(
        encoded_span.first(wick::wal::kWalRecordHeaderBytes));
    ASSERT_TRUE(header);
    auto decoded = wick::wal::decode_log_record(
        header.value(),
        encoded_span.first(wick::wal::kWalRecordHeaderBytes),
        encoded_span.subspan(wick::wal::kWalRecordHeaderBytes));

    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().type, record.type);
    EXPECT_EQ(decoded.value().lsn, record.lsn);
    EXPECT_EQ(decoded.value().transaction_id, record.transaction_id);
    EXPECT_EQ(decoded.value().mutation_sequence,
              record.mutation_sequence);
    EXPECT_EQ(decoded.value().payload, record.payload);
  }
}

TEST(WalLogRecordTest, DetectsHeaderAndPayloadCorruption) {
  const LogRecord record{
      .type = LogRecordType::kDelete,
      .lsn = 7,
      .transaction_id = 4,
      .mutation_sequence = 4,
      .payload = {std::byte{'R'}, std::byte{'E'}, std::byte{'C'}},
  };
  auto header_corrupt = wick::wal::encode_log_record(record);
  auto payload_corrupt = wick::wal::encode_log_record(record);
  ASSERT_TRUE(header_corrupt);
  ASSERT_TRUE(payload_corrupt);
  header_corrupt.value()[12] ^= std::byte{0x01};
  payload_corrupt.value().back() ^= std::byte{0x01};

  for (const auto* encoded :
       {&header_corrupt.value(), &payload_corrupt.value()}) {
    const auto bytes = std::span(*encoded);
    auto header = wick::wal::decode_log_record_header(
        bytes.first(wick::wal::kWalRecordHeaderBytes));
    ASSERT_TRUE(header);
    const auto decoded = wick::wal::decode_log_record(
        header.value(),
        bytes.first(wick::wal::kWalRecordHeaderBytes),
        bytes.subspan(wick::wal::kWalRecordHeaderBytes));
    ASSERT_FALSE(decoded);
    EXPECT_EQ(decoded.error().code, ErrorCode::kCorruptionDetected);
  }
}

TEST(WalLogRecordTest, RejectsInvalidTransactionShapes) {
  const std::vector<LogRecord> invalid{
      {
          .type = LogRecordType::kInsert,
          .lsn = 1,
          .transaction_id = 1,
          .mutation_sequence = 1,
          .payload = {},
      },
      {
          .type = LogRecordType::kCommit,
          .lsn = 2,
          .transaction_id = 1,
          .mutation_sequence = 1,
          .payload = {std::byte{0}},
      },
      {
          .type = LogRecordType::kCheckpoint,
          .lsn = 3,
          .transaction_id = 1,
          .mutation_sequence = 0,
          .payload = {},
      },
      {
          .type = LogRecordType::kDelete,
          .lsn = 4,
          .transaction_id = 2,
          .mutation_sequence = 3,
          .payload = {std::byte{0}},
      },
  };

  for (const auto& record : invalid) {
    const auto encoded = wick::wal::encode_log_record(record);
    ASSERT_FALSE(encoded);
    EXPECT_EQ(encoded.error().code, ErrorCode::kInvalidArgument);
  }
}

}  // namespace
