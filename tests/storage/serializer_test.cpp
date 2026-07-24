#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "rune/collection.hpp"
#include "rune/common/checksum.hpp"
#include "rune/error.hpp"
#include "rune/metadata.hpp"
#include "rune/storage/serializer.hpp"
#include "rune/vector/distance.hpp"

namespace {

using rune::CollectionConfig;
using rune::ErrorCode;
using rune::storage::Mutation;
using rune::storage::MutationType;
using rune::vector::DistanceMetric;

constexpr CollectionConfig kConfig{
    .name = "records",
    .dimensions = 3,
    .metric = DistanceMetric::kEuclidean,
};

void write_u32(std::vector<std::byte>& bytes, std::size_t offset,
               std::uint32_t value) {
  for (unsigned int byte = 0; byte < 4U; ++byte) {
    bytes[offset + byte] =
        static_cast<std::byte>((value >> (byte * 8U)) & 0xFFU);
  }
}

void append_u32(std::vector<std::byte>& bytes, std::uint32_t value) {
  const auto offset = bytes.size();
  bytes.resize(offset + sizeof(value));
  write_u32(bytes, offset, value);
}

void append_u64(std::vector<std::byte>& bytes, std::uint64_t value) {
  for (unsigned int byte = 0; byte < 8U; ++byte) {
    bytes.push_back(
        static_cast<std::byte>((value >> (byte * 8U)) & 0xFFU));
  }
}

TEST(StorageSerializerTest, EncodesAndValidatesRecordsHeader) {
  const auto header = rune::storage::encode_records_file_header();

  EXPECT_TRUE(rune::storage::validate_records_file_header(header));
  EXPECT_EQ(header.size(), rune::storage::kRecordsFileHeaderBytes);
}

TEST(StorageSerializerTest, RejectsMalformedRecordsHeader) {
  auto header = rune::storage::encode_records_file_header();
  header[0] = std::byte{'X'};

  const auto status = rune::storage::validate_records_file_header(header);

  ASSERT_FALSE(status);
  EXPECT_EQ(status.error().code, ErrorCode::kCorruptionDetected);
}

TEST(StorageSerializerTest, RoundTripsInsertFrame) {
  const auto created_at = std::chrono::system_clock::time_point{
      std::chrono::milliseconds(1'700'000'000'123)};
  const Mutation mutation{
      .type = MutationType::kInsert,
      .external_id = "record-1",
      .vector = {1.0F, -2.0F, 3.5F},
      .sequence = 42,
      .created_at = created_at,
      .metadata =
          {
              {"active", true},
              {"field", std::string("biology")},
              {"score", 9.5},
              {"tags", rune::MetadataArray{std::string("vision"),
                                            std::int64_t{2026}}},
          },
  };

  const auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);
  ASSERT_TRUE(encoded);
  ASSERT_GT(encoded.value().size(), rune::storage::kMutationFrameHeaderBytes);
  const auto header = rune::storage::decode_mutation_frame_header(
      std::span(encoded.value()).first(rune::storage::kMutationFrameHeaderBytes));
  ASSERT_TRUE(header);
  const auto decoded = rune::storage::decode_mutation_payload(
      header.value(),
      std::span(encoded.value()).subspan(rune::storage::kMutationFrameHeaderBytes), kConfig);

  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded.value().type, MutationType::kInsert);
  EXPECT_EQ(decoded.value().external_id, mutation.external_id);
  EXPECT_EQ(decoded.value().vector, mutation.vector);
  EXPECT_EQ(decoded.value().sequence, mutation.sequence);
  EXPECT_EQ(decoded.value().created_at, created_at);
  EXPECT_EQ(decoded.value().metadata, mutation.metadata);
  EXPECT_EQ(header.value().format_version,
            rune::storage::kMutationFrameFormatVersion);
}

TEST(StorageSerializerTest, RoundTripsDeleteFrame) {
  const Mutation mutation{
      .type = MutationType::kDelete,
      .external_id = "record-1",
      .vector = {},
      .sequence = 9,
      .metadata = {},
  };

  const auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);
  ASSERT_TRUE(encoded);
  const auto header = rune::storage::decode_mutation_frame_header(
      std::span(encoded.value()).first(rune::storage::kMutationFrameHeaderBytes));
  ASSERT_TRUE(header);
  const auto decoded = rune::storage::decode_mutation_payload(
      header.value(),
      std::span(encoded.value()).subspan(rune::storage::kMutationFrameHeaderBytes), kConfig);

  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded.value().type, MutationType::kDelete);
  EXPECT_EQ(decoded.value().external_id, mutation.external_id);
  EXPECT_TRUE(decoded.value().vector.empty());
}

TEST(StorageSerializerTest, DetectsChecksumCorruption) {
  const Mutation mutation{
      .type = MutationType::kInsert,
      .external_id = "record-1",
      .vector = {1.0F, 2.0F, 3.0F},
      .sequence = 1,
      .metadata = {},
  };
  auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);
  ASSERT_TRUE(encoded);
  encoded.value().back() ^= std::byte{0x01};
  const auto header = rune::storage::decode_mutation_frame_header(
      std::span(encoded.value()).first(rune::storage::kMutationFrameHeaderBytes));
  ASSERT_TRUE(header);

  const auto decoded = rune::storage::decode_mutation_payload(
      header.value(),
      std::span(encoded.value()).subspan(rune::storage::kMutationFrameHeaderBytes), kConfig);

  ASSERT_FALSE(decoded);
  EXPECT_EQ(decoded.error().code, ErrorCode::kCorruptionDetected);
}

TEST(StorageSerializerTest, RejectsDimensionMismatch) {
  const Mutation mutation{
      .type = MutationType::kInsert,
      .external_id = "record-1",
      .vector = {1.0F, 2.0F},
      .sequence = 1,
      .metadata = {},
  };

  const auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);

  ASSERT_FALSE(encoded);
  EXPECT_EQ(encoded.error().code, ErrorCode::kDimensionMismatch);
}

TEST(StorageSerializerTest, AcceptsLegacyInsertPayloadWithEmptyMetadata) {
  constexpr std::string_view kId = "legacy";
  const auto created_at = std::chrono::milliseconds(1'700'000'000'123);
  std::vector<std::byte> payload;
  append_u32(payload, static_cast<std::uint32_t>(kId.size()));
  append_u32(payload, static_cast<std::uint32_t>(kConfig.dimensions));
  append_u64(payload, static_cast<std::uint64_t>(created_at.count()));
  for (const char character : kId) {
    payload.push_back(
        static_cast<std::byte>(static_cast<unsigned char>(character)));
  }
  for (const float value : {1.0F, 2.0F, 3.0F}) {
    append_u32(payload, std::bit_cast<std::uint32_t>(value));
  }
  const rune::storage::MutationFrameHeader header{
      .format_version = rune::storage::kLegacyMutationFrameFormatVersion,
      .type = rune::storage::MutationType::kInsert,
      .payload_bytes = static_cast<std::uint32_t>(payload.size()),
      .payload_checksum = rune::crc32(payload),
      .sequence = 7,
  };

  const auto decoded =
      rune::storage::decode_mutation_payload(header, payload, kConfig);

  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded.value().external_id, kId);
  EXPECT_EQ(decoded.value().vector,
            (std::vector<float>{1.0F, 2.0F, 3.0F}));
  EXPECT_TRUE(decoded.value().metadata.empty());
}

TEST(StorageSerializerTest, AcceptsLegacyMutationFrameHeader) {
  const Mutation mutation{
      .type = MutationType::kDelete,
      .external_id = "record-1",
      .vector = {},
      .sequence = 1,
      .metadata = {},
  };
  auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);
  ASSERT_TRUE(encoded);
  encoded.value()[4] =
      static_cast<std::byte>(
          rune::storage::kLegacyMutationFrameFormatVersion);
  encoded.value()[5] = std::byte{0};

  const auto header = rune::storage::decode_mutation_frame_header(
      std::span(encoded.value()).first(
          rune::storage::kMutationFrameHeaderBytes));

  ASSERT_TRUE(header);
  EXPECT_EQ(header.value().format_version,
            rune::storage::kLegacyMutationFrameFormatVersion);
}

TEST(StorageSerializerTest, RejectsMalformedMetadataJsonWithValidChecksum) {
  const Mutation mutation{
      .type = MutationType::kInsert,
      .external_id = "record-1",
      .vector = {1.0F, 2.0F, 3.0F},
      .sequence = 1,
      .metadata = {{"field", std::string("biology")}},
  };
  auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);
  ASSERT_TRUE(encoded);
  encoded.value().back() = std::byte{']'};
  const auto payload =
      std::span(encoded.value()).subspan(
          rune::storage::kMutationFrameHeaderBytes);
  write_u32(encoded.value(), 12, rune::crc32(payload));
  const auto header = rune::storage::decode_mutation_frame_header(
      std::span(encoded.value()).first(
          rune::storage::kMutationFrameHeaderBytes));
  ASSERT_TRUE(header);

  const auto decoded =
      rune::storage::decode_mutation_payload(header.value(), payload, kConfig);

  ASSERT_FALSE(decoded);
  EXPECT_EQ(decoded.error().code, ErrorCode::kCorruptionDetected);
}

}  // namespace
