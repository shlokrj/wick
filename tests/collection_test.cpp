#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/metadata.hpp"
#include "rune/vector/distance.hpp"

namespace {

using rune::Collection;
using rune::CollectionConfig;
using rune::ErrorCode;
using rune::vector::DistanceMetric;

TEST(CollectionTest, ValidatesCollectionConfiguration) {
  auto valid = Collection::create(
      CollectionConfig{.name = "research-papers_2026", .dimensions = 384,
                       .metric = DistanceMetric::kCosine});
  auto uppercase = Collection::create(
      CollectionConfig{.name = "Papers", .dimensions = 384,
                       .metric = DistanceMetric::kCosine});
  auto path = Collection::create(
      CollectionConfig{.name = "../papers", .dimensions = 384,
                       .metric = DistanceMetric::kCosine});
  auto zero_dimensions = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 0,
                       .metric = DistanceMetric::kCosine});
  auto excessive_dimensions = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = rune::kMaxVectorDimensions + 1,
                       .metric = DistanceMetric::kCosine});
  auto invalid_metric = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 384,
                       .metric = static_cast<DistanceMetric>(99)});

  EXPECT_TRUE(valid);
  ASSERT_FALSE(uppercase);
  ASSERT_FALSE(path);
  ASSERT_FALSE(zero_dimensions);
  ASSERT_FALSE(excessive_dimensions);
  ASSERT_FALSE(invalid_metric);
  EXPECT_EQ(uppercase.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(path.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(zero_dimensions.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(excessive_dimensions.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(invalid_metric.error().code, ErrorCode::kInvalidArgument);
}

TEST(CollectionTest, InsertsAndRetrievesRecordSnapshot) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 3,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  std::array<float, 3> values{1.0F, 2.0F, 3.0F};
  rune::Metadata metadata{
      {"field", std::string("biology")},
      {"year", std::int64_t{2026}},
  };

  const auto inserted = collection.insert("paper-001", values, metadata);
  values[0] = 99.0F;
  metadata["year"] = std::int64_t{1999};
  const auto retrieved = collection.get("paper-001");

  ASSERT_TRUE(inserted);
  ASSERT_TRUE(retrieved);
  EXPECT_EQ(inserted.value().value, 0U);
  EXPECT_EQ(retrieved.value().internal_id, inserted.value());
  EXPECT_EQ(retrieved.value().external_id, "paper-001");
  EXPECT_EQ(retrieved.value().vector, (std::vector<float>{1.0F, 2.0F, 3.0F}));
  EXPECT_EQ(std::get<std::int64_t>(retrieved.value().metadata.at("year")), 2026);
  EXPECT_FALSE(retrieved.value().deleted);
  EXPECT_EQ(collection.active_size(), 1U);
  EXPECT_EQ(collection.allocated_size(), 1U);
}

TEST(CollectionTest, RejectsInvalidMetadataWithoutMutation) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 2> kValues{1.0F, 2.0F};
  const rune::Metadata invalid{
      {"score", std::numeric_limits<double>::quiet_NaN()}};

  const auto inserted = collection.insert("paper-001", kValues, invalid);

  ASSERT_FALSE(inserted);
  EXPECT_EQ(inserted.error().code, ErrorCode::kInvalidMetadata);
  EXPECT_EQ(collection.active_size(), 0U);
  EXPECT_EQ(collection.allocated_size(), 0U);
}

TEST(CollectionTest, RejectsInvalidRecordIdsWithoutMutation) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 2> kValues{1.0F, 2.0F};
  const std::string too_long(rune::kMaxExternalIdBytes + 1, 'a');

  const auto empty = collection.insert("", kValues);
  const auto control = collection.insert("paper\n001", kValues);
  const auto excessive = collection.insert(too_long, kValues);

  ASSERT_FALSE(empty);
  ASSERT_FALSE(control);
  ASSERT_FALSE(excessive);
  EXPECT_EQ(empty.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(control.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(excessive.error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(collection.active_size(), 0U);
  EXPECT_EQ(collection.allocated_size(), 0U);
}

TEST(CollectionTest, RejectsInvalidVectorsWithoutMutation) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kCosine});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 1> kWrongDimensions{1.0F};
  constexpr std::array<float, 2> kZero{};
  constexpr std::array<float, 2> kNonFinite{1.0F,
                                            std::numeric_limits<float>::infinity()};

  const auto wrong_dimensions = collection.insert("wrong-dimensions", kWrongDimensions);
  const auto zero = collection.insert("zero", kZero);
  const auto non_finite = collection.insert("non-finite", kNonFinite);

  ASSERT_FALSE(wrong_dimensions);
  ASSERT_FALSE(zero);
  ASSERT_FALSE(non_finite);
  EXPECT_EQ(wrong_dimensions.error().code, ErrorCode::kDimensionMismatch);
  EXPECT_EQ(zero.error().code, ErrorCode::kZeroNormVector);
  EXPECT_EQ(non_finite.error().code, ErrorCode::kNonFiniteVector);
  EXPECT_EQ(collection.active_size(), 0U);
  EXPECT_EQ(collection.allocated_size(), 0U);
}

TEST(CollectionTest, RejectsDuplicateIdsIncludingDeletedIds) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 2> kFirst{1.0F, 2.0F};
  constexpr std::array<float, 2> kSecond{3.0F, 4.0F};

  ASSERT_TRUE(collection.insert("paper-001", kFirst));
  const auto active_duplicate = collection.insert("paper-001", kSecond);
  ASSERT_TRUE(collection.remove("paper-001"));
  const auto deleted_duplicate = collection.insert("paper-001", kSecond);

  ASSERT_FALSE(active_duplicate);
  ASSERT_FALSE(deleted_duplicate);
  EXPECT_EQ(active_duplicate.error().code, ErrorCode::kDuplicateId);
  EXPECT_EQ(deleted_duplicate.error().code, ErrorCode::kDuplicateId);
  EXPECT_EQ(collection.active_size(), 0U);
  EXPECT_EQ(collection.allocated_size(), 1U);
}

TEST(CollectionTest, LogicalDeleteHidesRecordFromReadsAndSearch) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 2> kDeleted{0.0F, 0.0F};
  constexpr std::array<float, 2> kActive{2.0F, 2.0F};
  constexpr std::array<float, 2> kQuery{0.0F, 0.0F};
  ASSERT_TRUE(collection.insert("deleted", kDeleted));
  ASSERT_TRUE(collection.insert("active", kActive));

  ASSERT_TRUE(collection.remove("deleted"));
  const auto retrieved = collection.get("deleted");
  const auto removed_again = collection.remove("deleted");
  const auto searched = collection.search(kQuery, 2);

  ASSERT_FALSE(retrieved);
  ASSERT_FALSE(removed_again);
  ASSERT_TRUE(searched);
  EXPECT_EQ(retrieved.error().code, ErrorCode::kRecordNotFound);
  EXPECT_EQ(removed_again.error().code, ErrorCode::kRecordNotFound);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "active");
  EXPECT_EQ(collection.active_size(), 1U);
  EXPECT_EQ(collection.allocated_size(), 2U);
}

TEST(CollectionTest, CompactsActiveRecordsAndRebuildsDenseIds) {
  auto created = Collection::create(
      CollectionConfig{
          .name = "papers",
          .dimensions = 2,
          .metric = DistanceMetric::kEuclidean,
          .index =
              {
                  .type = rune::index::IndexType::kHnsw,
                  .hnsw =
                      {
                          .m = 4,
                          .ef_construction = 16,
                          .ef_search = 8,
                          .seed = 77,
                      },
              },
      });
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 2> kFirst{0.0F, 0.0F};
  constexpr std::array<float, 2> kDeleted{1.0F, 0.0F};
  constexpr std::array<float, 2> kLast{2.0F, 0.0F};
  ASSERT_TRUE(collection.insert(
      "first", kFirst,
      rune::Metadata{{"position", std::int64_t{1}}}));
  ASSERT_TRUE(collection.insert("deleted", kDeleted));
  ASSERT_TRUE(collection.insert(
      "last", kLast,
      rune::Metadata{{"position", std::int64_t{3}}}));
  ASSERT_TRUE(collection.remove("deleted"));
  EXPECT_EQ(collection.tombstone_size(), 1U);
  EXPECT_DOUBLE_EQ(collection.tombstone_ratio(), 1.0 / 3.0);

  const auto active = collection.active_records();
  auto compacted = collection.compacted();

  ASSERT_EQ(active.size(), 2U);
  EXPECT_EQ(active[0].external_id, "first");
  EXPECT_EQ(active[1].external_id, "last");
  ASSERT_TRUE(compacted);
  EXPECT_EQ(compacted.value().active_size(), 2U);
  EXPECT_EQ(compacted.value().allocated_size(), 2U);
  EXPECT_EQ(compacted.value().tombstone_size(), 0U);
  EXPECT_DOUBLE_EQ(compacted.value().tombstone_ratio(), 0.0);
  auto first = compacted.value().get("first");
  auto last = compacted.value().get("last");
  ASSERT_TRUE(first);
  ASSERT_TRUE(last);
  EXPECT_EQ(first.value().internal_id.value, 0U);
  EXPECT_EQ(last.value().internal_id.value, 1U);
  EXPECT_EQ(std::get<std::int64_t>(
                last.value().metadata.at("position")),
            3);

  auto searched = compacted.value().search(kLast, 2);
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 2U);
  EXPECT_EQ(searched.value()[0].external_id, "last");
  EXPECT_DOUBLE_EQ(searched.value()[0].distance, 0.0);
  EXPECT_TRUE(compacted.value().insert("deleted", kDeleted));
}

TEST(CollectionTest, ExactSearchMaintainsBoundedSortedTopKWithStableTies) {
  auto created = Collection::create(
      CollectionConfig{.name = "numbers", .dimensions = 1,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 1> kZero{0.0F};
  constexpr std::array<float, 1> kThree{3.0F};
  constexpr std::array<float, 1> kFive{5.0F};
  constexpr std::array<float, 1> kTen{10.0F};
  constexpr std::array<float, 1> kQuery{4.0F};
  ASSERT_TRUE(collection.insert("zero", kZero));
  ASSERT_TRUE(collection.insert("three", kThree));
  ASSERT_TRUE(collection.insert("five", kFive));
  ASSERT_TRUE(collection.insert("ten", kTen));

  const auto searched = collection.search(kQuery, 3);

  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 3U);
  EXPECT_EQ(searched.value()[0].external_id, "three");
  EXPECT_DOUBLE_EQ(searched.value()[0].distance, 1.0);
  EXPECT_EQ(searched.value()[1].external_id, "five");
  EXPECT_DOUBLE_EQ(searched.value()[1].distance, 1.0);
  EXPECT_EQ(searched.value()[2].external_id, "zero");
  EXPECT_DOUBLE_EQ(searched.value()[2].distance, 16.0);
}

TEST(CollectionTest, SearchUsesMetricSpecificLowerIsBetterDistances) {
  auto cosine_created = Collection::create(
      CollectionConfig{.name = "cosine", .dimensions = 2,
                       .metric = DistanceMetric::kCosine});
  auto dot_created = Collection::create(
      CollectionConfig{.name = "dot", .dimensions = 2,
                       .metric = DistanceMetric::kDotProduct});
  ASSERT_TRUE(cosine_created);
  ASSERT_TRUE(dot_created);
  auto cosine = std::move(cosine_created).value();
  auto dot = std::move(dot_created).value();
  constexpr std::array<float, 2> kQuery{1.0F, 0.0F};
  constexpr std::array<float, 2> kAligned{2.0F, 0.0F};
  constexpr std::array<float, 2> kOrthogonal{0.0F, 1.0F};
  constexpr std::array<float, 2> kLargerDot{5.0F, 1.0F};
  ASSERT_TRUE(cosine.insert("orthogonal", kOrthogonal));
  ASSERT_TRUE(cosine.insert("aligned", kAligned));
  ASSERT_TRUE(dot.insert("aligned", kAligned));
  ASSERT_TRUE(dot.insert("larger", kLargerDot));

  const auto cosine_results = cosine.search(kQuery, 2);
  const auto dot_results = dot.search(kQuery, 2);

  ASSERT_TRUE(cosine_results);
  ASSERT_TRUE(dot_results);
  EXPECT_EQ(cosine_results.value()[0].external_id, "aligned");
  EXPECT_DOUBLE_EQ(cosine_results.value()[0].distance, 0.0);
  EXPECT_EQ(dot_results.value()[0].external_id, "larger");
  EXPECT_DOUBLE_EQ(dot_results.value()[0].distance, -5.0);
}

TEST(CollectionTest, SearchValidatesTopKAndQuery) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  const auto collection = std::move(created).value();
  constexpr std::array<float, 2> kValid{1.0F, 2.0F};
  constexpr std::array<float, 1> kWrongDimensions{1.0F};

  const auto zero_top_k = collection.search(kValid, 0);
  const auto wrong_dimensions = collection.search(kWrongDimensions, 1);

  ASSERT_FALSE(zero_top_k);
  ASSERT_FALSE(wrong_dimensions);
  EXPECT_EQ(zero_top_k.error().code, ErrorCode::kInvalidTopK);
  EXPECT_EQ(wrong_dimensions.error().code, ErrorCode::kDimensionMismatch);
}

TEST(CollectionTest, ExactSearchFiltersBeforeRankingCandidates) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 1,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();
  constexpr std::array<float, 1> kClosest{0.0F};
  constexpr std::array<float, 1> kEligible{1.0F};
  constexpr std::array<float, 1> kQuery{0.0F};
  ASSERT_TRUE(collection.insert(
      "physics", kClosest,
      rune::Metadata{{"field", std::string("physics")},
                     {"year", std::int64_t{2026}}}));
  ASSERT_TRUE(collection.insert(
      "biology", kEligible,
      rune::Metadata{{"field", std::string("biology")},
                     {"year", std::int64_t{2025}}}));
  const auto filter = rune::FilterExpression::all({
      rune::FilterExpression::comparison(
          {.field = "field",
           .operation = rune::FilterOperator::kEqual,
           .value = std::string("biology")}),
      rune::FilterExpression::comparison(
          {.field = "year",
           .operation = rune::FilterOperator::kGreaterThanOrEqual,
           .value = std::int64_t{2024}}),
  });

  const auto searched = collection.search(kQuery, 1, &filter);

  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "biology");
  EXPECT_DOUBLE_EQ(searched.value()[0].distance, 1.0);
}

TEST(CollectionTest, RejectsInvalidFilterBeforeSearch) {
  auto created = Collection::create(
      CollectionConfig{.name = "papers", .dimensions = 1,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  const auto collection = std::move(created).value();
  constexpr std::array<float, 1> kQuery{0.0F};
  const auto invalid = rune::FilterExpression::all({});

  const auto searched = collection.search(kQuery, 1, &invalid);

  ASSERT_FALSE(searched);
  EXPECT_EQ(searched.error().code, ErrorCode::kInvalidFilter);
}

TEST(CollectionTest, HandlesOneHundredThousandRecords) {
  constexpr std::size_t kRecordCount = 100'000;
  auto created = Collection::create(
      CollectionConfig{.name = "scale", .dimensions = 2,
                       .metric = DistanceMetric::kEuclidean});
  ASSERT_TRUE(created);
  auto collection = std::move(created).value();

  for (std::size_t index = 0; index < kRecordCount; ++index) {
    const std::array<float, 2> vector{static_cast<float>(index), 1.0F};
    ASSERT_TRUE(collection.insert("record-" + std::to_string(index), vector));
  }

  const auto retrieved = collection.get("record-54321");
  constexpr std::array<float, 2> kQuery{99'999.0F, 1.0F};
  const auto searched = collection.search(kQuery, 1);
  ASSERT_TRUE(collection.remove("record-50000"));

  ASSERT_TRUE(retrieved);
  ASSERT_TRUE(searched);
  EXPECT_FLOAT_EQ(retrieved.value().vector[0], 54'321.0F);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "record-99999");
  EXPECT_EQ(collection.active_size(), kRecordCount - 1);
  EXPECT_EQ(collection.allocated_size(), kRecordCount);
}

}  // namespace
