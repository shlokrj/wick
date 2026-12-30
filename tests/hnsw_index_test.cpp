#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/index/hnsw_index.hpp"
#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/metadata.hpp"
#include "wick/record.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"

namespace {

using wick::Collection;
using wick::CollectionConfig;
using wick::InternalId;
using wick::Record;
using wick::index::HnswConfig;
using wick::index::HnswIndex;
using wick::index::IndexConfig;
using wick::index::IndexType;
using wick::vector::DistanceMetric;

Record make_record(std::uint64_t id, std::vector<float> vector,
                   wick::Metadata metadata = {}) {
  return {
      .internal_id = InternalId{id},
      .external_id = "record-" + std::to_string(id),
      .vector = std::move(vector),
      .metadata = std::move(metadata),
      .created_at = {},
  };
}

IndexConfig hnsw_config(std::size_t m = 8, std::size_t ef_construction = 64,
                        std::size_t ef_search = 32,
                        std::uint64_t seed = 42) {
  return {
      .type = IndexType::kHnsw,
      .hnsw =
          {
              .m = m,
              .ef_construction = ef_construction,
              .ef_search = ef_search,
              .seed = seed,
          },
  };
}

TEST(HnswIndexTest, FixedSeedReproducesLevelsAndGraph) {
  const HnswConfig config{
      .m = 4,
      .ef_construction = 32,
      .ef_search = 16,
      .seed = 1'234,
  };
  HnswIndex first(config, DistanceMetric::kEuclidean);
  HnswIndex second(config, DistanceMetric::kEuclidean);
  std::vector<Record> records;

  for (std::uint64_t id = 0; id < 128; ++id) {
    records.push_back(make_record(
        id, {static_cast<float>(id % 17U), static_cast<float>(id / 17U)}));
    ASSERT_TRUE(first.insert(InternalId{id}, records));
    ASSERT_TRUE(second.insert(InternalId{id}, records));
  }

  EXPECT_EQ(first.entry_point(), second.entry_point());
  EXPECT_EQ(first.max_level(), second.max_level());
  for (std::uint64_t id = 0; id < records.size(); ++id) {
    const InternalId internal_id{id};
    ASSERT_EQ(first.node_level(internal_id), second.node_level(internal_id));
    ASSERT_TRUE(first.node_level(internal_id).has_value());
    for (std::size_t level = 0;
         level <= *first.node_level(internal_id); ++level) {
      const auto left = first.neighbors(internal_id, level);
      const auto right = second.neighbors(internal_id, level);
      EXPECT_EQ(std::vector<InternalId>(left.begin(), left.end()),
                std::vector<InternalId>(right.begin(), right.end()));

      const std::size_t degree_limit = level == 0 ? config.m * 2U : config.m;
      EXPECT_LE(left.size(), degree_limit);
      std::set<InternalId> unique(left.begin(), left.end());
      EXPECT_EQ(unique.size(), left.size());
      EXPECT_FALSE(unique.contains(internal_id));
    }
  }
}

TEST(HnswIndexTest, HandlesSmallCollectionsDuplicateVectorsAndLargeTopK) {
  auto created = Collection::create({
      .name = "small",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(),
  });
  ASSERT_TRUE(created);
  Collection collection = std::move(created).value();

  const std::array<float, 2> duplicate{1.0F, 1.0F};
  ASSERT_TRUE(collection.insert("first", duplicate));
  ASSERT_TRUE(collection.insert("second", duplicate));
  ASSERT_TRUE(collection.insert("far", std::array<float, 2>{9.0F, 9.0F}));

  const auto searched = collection.search(duplicate, 10);
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 3U);
  EXPECT_EQ(searched.value()[0].external_id, "first");
  EXPECT_EQ(searched.value()[1].external_id, "second");
  EXPECT_DOUBLE_EQ(searched.value()[0].distance, 0.0);
  EXPECT_DOUBLE_EQ(searched.value()[1].distance, 0.0);
}

TEST(HnswIndexTest, UsesConfiguredCosineAndDotProductDistances) {
  auto cosine_created = Collection::create({
      .name = "cosine",
      .dimensions = 2,
      .metric = DistanceMetric::kCosine,
      .index = hnsw_config(),
  });
  auto dot_created = Collection::create({
      .name = "dot",
      .dimensions = 2,
      .metric = DistanceMetric::kDotProduct,
      .index = hnsw_config(),
  });
  ASSERT_TRUE(cosine_created);
  ASSERT_TRUE(dot_created);
  Collection cosine = std::move(cosine_created).value();
  Collection dot = std::move(dot_created).value();

  ASSERT_TRUE(cosine.insert("aligned", std::array<float, 2>{2.0F, 0.0F}));
  ASSERT_TRUE(
      cosine.insert("orthogonal", std::array<float, 2>{0.0F, 1.0F}));
  ASSERT_TRUE(dot.insert("strong", std::array<float, 2>{3.0F, 0.0F}));
  ASSERT_TRUE(dot.insert("weak", std::array<float, 2>{1.0F, 0.0F}));
  ASSERT_TRUE(dot.insert("opposite", std::array<float, 2>{-1.0F, 0.0F}));

  const std::array<float, 2> query{1.0F, 0.0F};
  const auto cosine_results = cosine.search(query, 2);
  const auto dot_results = dot.search(query, 3);
  ASSERT_TRUE(cosine_results);
  ASSERT_TRUE(dot_results);
  EXPECT_EQ(cosine_results.value()[0].external_id, "aligned");
  EXPECT_DOUBLE_EQ(cosine_results.value()[0].distance, 0.0);
  EXPECT_EQ(dot_results.value()[0].external_id, "strong");
  EXPECT_DOUBLE_EQ(dot_results.value()[0].distance, -3.0);
  EXPECT_EQ(dot_results.value()[2].external_id, "opposite");
}

TEST(HnswIndexTest, TombstonesRemainTraversableAndAreNotReturned) {
  auto created = Collection::create({
      .name = "deletions",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(4, 32, 2, 91),
  });
  ASSERT_TRUE(created);
  Collection collection = std::move(created).value();

  for (std::size_t index = 0; index < 40; ++index) {
    const std::array<float, 2> vector{
        static_cast<float>(index), static_cast<float>(index % 3U)};
    ASSERT_TRUE(collection.insert("item-" + std::to_string(index), vector));
  }
  ASSERT_TRUE(collection.remove("item-20"));

  const std::array<float, 2> query{20.0F, 2.0F};
  const auto searched =
      collection.search(query, 5, nullptr, {.ef_search = 2});
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 5U);
  EXPECT_TRUE(std::ranges::none_of(searched.value(), [](const auto& result) {
    return result.external_id == "item-20";
  }));
}

TEST(HnswIndexTest, AdaptivelyOversamplesForMetadataFilters) {
  auto created = Collection::create({
      .name = "filtered",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(4, 32, 1, 77),
  });
  ASSERT_TRUE(created);
  Collection collection = std::move(created).value();

  for (std::size_t index = 0; index < 64; ++index) {
    const std::array<float, 2> vector{
        static_cast<float>(index), static_cast<float>(index % 5U)};
    wick::Metadata metadata{
        {"group", index >= 60U ? std::string("rare") : std::string("common")}};
    ASSERT_TRUE(collection.insert("item-" + std::to_string(index), vector,
                                  std::move(metadata)));
  }

  const auto filter = wick::FilterExpression::comparison({
      .field = "group",
      .operation = wick::FilterOperator::kEqual,
      .value = std::string("rare"),
  });
  const std::array<float, 2> query{0.0F, 0.0F};
  const auto searched =
      collection.search(query, 4, &filter, {.ef_search = 1});
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 4U);
  for (const auto& result : searched.value()) {
    EXPECT_GE(std::stoul(result.external_id.substr(5)), 60U);
  }
}

TEST(HnswIndexTest, ValidatesConfigurationAndSearchBreadth) {
  auto invalid_m = Collection::create({
      .name = "bad-m",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(1, 32, 16),
  });
  ASSERT_FALSE(invalid_m);
  EXPECT_EQ(invalid_m.error().code, wick::ErrorCode::kInvalidArgument);

  auto invalid_construction = Collection::create({
      .name = "bad-ef",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(16, 8, 16),
  });
  ASSERT_FALSE(invalid_construction);
  EXPECT_EQ(invalid_construction.error().code,
            wick::ErrorCode::kInvalidArgument);

  auto exact = Collection::create({
      .name = "exact",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
  });
  ASSERT_TRUE(exact);
  ASSERT_TRUE(exact.value().insert(
      "one", std::array<float, 2>{1.0F, 1.0F}));
  const auto exact_with_ef = exact.value().search(
      std::array<float, 2>{1.0F, 1.0F}, 1, nullptr, {.ef_search = 8});
  ASSERT_FALSE(exact_with_ef);
  EXPECT_EQ(exact_with_ef.error().code, wick::ErrorCode::kInvalidArgument);
}

TEST(HnswIndexTest, RecallAtTenExceedsDeterministicTarget) {
  constexpr std::size_t kDimensions = 16;
  constexpr std::size_t kRecords = 1'000;
  constexpr std::size_t kQueries = 40;
  constexpr std::size_t kTopK = 10;

  auto exact_created = Collection::create({
      .name = "exact-recall",
      .dimensions = kDimensions,
      .metric = DistanceMetric::kEuclidean,
  });
  auto hnsw_created = Collection::create({
      .name = "hnsw-recall",
      .dimensions = kDimensions,
      .metric = DistanceMetric::kEuclidean,
      .index = hnsw_config(16, 128, 80, 2026),
  });
  ASSERT_TRUE(exact_created);
  ASSERT_TRUE(hnsw_created);
  Collection exact = std::move(exact_created).value();
  Collection hnsw = std::move(hnsw_created).value();

  std::mt19937 generator(44);
  std::normal_distribution<float> distribution(0.0F, 1.0F);
  for (std::size_t record = 0; record < kRecords; ++record) {
    std::vector<float> vector(kDimensions);
    std::ranges::generate(vector, [&] { return distribution(generator); });
    const std::string id = "point-" + std::to_string(record);
    ASSERT_TRUE(exact.insert(id, vector));
    ASSERT_TRUE(hnsw.insert(id, vector));
  }

  std::size_t matches = 0;
  for (std::size_t query_index = 0; query_index < kQueries; ++query_index) {
    std::vector<float> query(kDimensions);
    std::ranges::generate(query, [&] { return distribution(generator); });
    const auto ground_truth = exact.search(query, kTopK);
    const auto approximate =
        hnsw.search(query, kTopK, nullptr, {.ef_search = 80});
    ASSERT_TRUE(ground_truth);
    ASSERT_TRUE(approximate);
    ASSERT_EQ(ground_truth.value().size(), kTopK);
    ASSERT_EQ(approximate.value().size(), kTopK);

    std::unordered_set<std::string> exact_ids;
    for (const auto& result : ground_truth.value()) {
      exact_ids.insert(result.external_id);
    }
    for (const auto& result : approximate.value()) {
      matches += exact_ids.contains(result.external_id) ? 1U : 0U;
    }
  }

  const double recall =
      static_cast<double>(matches) /
      static_cast<double>(kQueries * kTopK);
  EXPECT_GE(recall, 0.90);
}

TEST(HnswSnapshotTest, RoundTripsGraphAndContinuesDeterministicLevels) {
  const HnswConfig config{
      .m = 8,
      .ef_construction = 64,
      .ef_search = 24,
      .seed = 8'080,
  };
  HnswIndex original(config, DistanceMetric::kEuclidean);
  std::vector<Record> records;
  for (std::uint64_t id = 0; id < 100; ++id) {
    records.push_back(make_record(
        id, {static_cast<float>(id % 13U), static_cast<float>(id / 13U)}));
    ASSERT_TRUE(original.insert(InternalId{id}, records));
  }
  ASSERT_TRUE(original.remove(InternalId{47}));
  records[47].deleted = true;

  auto snapshot = original.serialize(101);
  ASSERT_TRUE(snapshot);
  auto restored = HnswIndex::restore(snapshot.value(), config,
                                     DistanceMetric::kEuclidean, records, 101);
  ASSERT_TRUE(restored);
  EXPECT_EQ(restored.value()->entry_point(), original.entry_point());
  EXPECT_EQ(restored.value()->max_level(), original.max_level());
  for (std::uint64_t id = 0; id < records.size(); ++id) {
    const InternalId internal_id{id};
    EXPECT_EQ(restored.value()->node_level(internal_id),
              original.node_level(internal_id));
    EXPECT_EQ(restored.value()->is_deleted(internal_id),
              original.is_deleted(internal_id));
    ASSERT_TRUE(original.node_level(internal_id).has_value());
    for (std::size_t level = 0;
         level <= *original.node_level(internal_id); ++level) {
      const auto expected = original.neighbors(internal_id, level);
      const auto actual = restored.value()->neighbors(internal_id, level);
      EXPECT_EQ(std::vector<InternalId>(actual.begin(), actual.end()),
                std::vector<InternalId>(expected.begin(), expected.end()));
    }
  }

  records.push_back(make_record(100, {2.5F, 9.0F}));
  ASSERT_TRUE(original.insert(InternalId{100}, records));
  ASSERT_TRUE(restored.value()->insert(InternalId{100}, records));
  EXPECT_EQ(restored.value()->node_level(InternalId{100}),
            original.node_level(InternalId{100}));
  const auto expected_neighbors = original.neighbors(InternalId{100}, 0);
  const auto actual_neighbors =
      restored.value()->neighbors(InternalId{100}, 0);
  EXPECT_EQ(std::vector<InternalId>(actual_neighbors.begin(),
                                    actual_neighbors.end()),
            std::vector<InternalId>(expected_neighbors.begin(),
                                    expected_neighbors.end()));
}

TEST(HnswSnapshotTest, RejectsCorruptionStalenessAndRecordMismatch) {
  const HnswConfig config{
      .m = 4,
      .ef_construction = 32,
      .ef_search = 16,
      .seed = 99,
  };
  HnswIndex index(config, DistanceMetric::kEuclidean);
  std::vector<Record> records;
  for (std::uint64_t id = 0; id < 8; ++id) {
    records.push_back(make_record(
        id, {static_cast<float>(id), static_cast<float>(id % 2U)}));
    ASSERT_TRUE(index.insert(InternalId{id}, records));
  }
  auto snapshot = index.serialize(8);
  ASSERT_TRUE(snapshot);

  auto corrupted = snapshot.value();
  corrupted.back() ^= std::byte{0x01};
  auto unsupported = snapshot.value();
  unsupported[8] = std::byte{0x02};
  const auto corrupt_result = HnswIndex::restore(
      corrupted, config, DistanceMetric::kEuclidean, records, 8);
  const auto unsupported_result = HnswIndex::restore(
      unsupported, config, DistanceMetric::kEuclidean, records, 8);
  const auto stale_result = HnswIndex::restore(
      snapshot.value(), config, DistanceMetric::kEuclidean, records, 9);
  const auto truncated_result = HnswIndex::restore(
      std::span(snapshot.value()).first(snapshot.value().size() - 1U), config,
      DistanceMetric::kEuclidean, records, 8);
  records[3].deleted = true;
  const auto tombstone_result = HnswIndex::restore(
      snapshot.value(), config, DistanceMetric::kEuclidean, records, 8);

  for (const auto* result :
       {&corrupt_result, &unsupported_result, &stale_result, &truncated_result,
        &tombstone_result}) {
    ASSERT_FALSE(*result);
    EXPECT_EQ(result->error().code, wick::ErrorCode::kCorruptionDetected);
  }
}

TEST(HnswSnapshotTest, RoundTripsAnEmptyGraph) {
  const HnswConfig config;
  HnswIndex index(config, DistanceMetric::kEuclidean);

  auto snapshot = index.serialize(0);
  ASSERT_TRUE(snapshot);
  const std::vector<Record> records;
  auto restored = HnswIndex::restore(snapshot.value(), config,
                                     DistanceMetric::kEuclidean, records, 0);

  ASSERT_TRUE(restored);
  EXPECT_EQ(restored.value()->size(), 0U);
  EXPECT_FALSE(restored.value()->entry_point().has_value());
}

TEST(HnswIndexTest, TracesTheVisitedPathWithoutChangingResults) {
  HnswIndex graph({.m = 4, .ef_construction = 32, .ef_search = 16, .seed = 7},
                  DistanceMetric::kEuclidean);
  std::vector<Record> records;
  for (std::uint64_t id = 0; id < 200; ++id) {
    records.push_back(make_record(id, {static_cast<float>(id % 20U),
                                       static_cast<float>(id / 20U)}));
    ASSERT_TRUE(graph.insert(InternalId{id}, records));
  }

  const std::vector<float> query{7.2F, 4.1F};
  wick::index::SearchTrace trace;
  const auto plain = graph.search(query, 5, records, nullptr, {});
  const auto traced = graph.search(query, 5, records, nullptr, {.trace = &trace});
  ASSERT_TRUE(plain);
  ASSERT_TRUE(traced);
  ASSERT_EQ(plain.value().size(), traced.value().size());
  for (std::size_t rank = 0; rank < plain.value().size(); ++rank) {
    EXPECT_EQ(plain.value()[rank].internal_id, traced.value()[rank].internal_id);
  }

  ASSERT_TRUE(trace.recorded);
  EXPECT_EQ(trace.compared, trace.steps.size());
  EXPECT_EQ(trace.steps.front().internal_id, *graph.entry_point());
  EXPECT_EQ(trace.steps.front().level, graph.max_level());
  std::set<std::uint64_t> bottom;
  for (const auto& step : trace.steps) {
    EXPECT_GE(*graph.node_level(step.internal_id), step.level);
    if (step.from != step.internal_id) {
      const auto neighbors = graph.neighbors(step.from, step.level);
      EXPECT_NE(std::ranges::find(neighbors, step.internal_id), neighbors.end());
    }
    if (step.level == 0) {
      bottom.insert(step.internal_id.value);
    }
  }
  for (const auto& result : traced.value()) {
    EXPECT_TRUE(bottom.contains(result.internal_id.value));
  }
}

}  // namespace
