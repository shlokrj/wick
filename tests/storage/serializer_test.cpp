#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "rune/collection.hpp"
#include "rune/error.hpp"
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
}

TEST(StorageSerializerTest, RoundTripsDeleteFrame) {
  const Mutation mutation{
      .type = MutationType::kDelete,
      .external_id = "record-1",
      .vector = {},
      .sequence = 9,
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
  };

  const auto encoded = rune::storage::encode_mutation_frame(mutation, kConfig);

  ASSERT_FALSE(encoded);
  EXPECT_EQ(encoded.error().code, ErrorCode::kDimensionMismatch);
}

}  // namespace
