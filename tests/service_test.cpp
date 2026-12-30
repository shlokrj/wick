#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/metadata.hpp"
#include "wick/service/wick_service.hpp"
#include "wick/storage/serializer.hpp"
#include "wick/storage/storage_engine.hpp"
#include "wick/vector/distance.hpp"
#include "wick/wal/log_record.hpp"

namespace {

using wick::CollectionConfig;
using wick::ErrorCode;
using wick::WickService;
using wick::vector::DistanceMetric;

class TempDataDirectory {
 public:
  TempDataDirectory()
      : path_(std::filesystem::temp_directory_path() /
              ("wick-service-test-" + std::to_string(next_directory_.fetch_add(1)))) {}

  TempDataDirectory(const TempDataDirectory&) = delete;
  TempDataDirectory& operator=(const TempDataDirectory&) = delete;

  ~TempDataDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

 private:
  static std::atomic<std::uint64_t> next_directory_;
  std::filesystem::path path_;
};

std::atomic<std::uint64_t> TempDataDirectory::next_directory_{0};

wick::index::IndexConfig persistent_hnsw_config() {
  return {
      .type = wick::index::IndexType::kHnsw,
      .hnsw =
          {
              .m = 8,
              .ef_construction = 64,
              .ef_search = 24,
              .seed = 2026,
          },
  };
}

void create_persistent_hnsw(const std::filesystem::path& data_directory,
                            std::size_t record_count) {
  auto opened = WickService::open(data_directory);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection({
      .name = "points",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = persistent_hnsw_config(),
  }));
  for (std::size_t point = 0; point < record_count; ++point) {
    const std::array<float, 2> vector{
        static_cast<float>(point), static_cast<float>(point % 7U)};
    ASSERT_TRUE(opened.value()->insert(
        "points", "point-" + std::to_string(point), vector));
  }
  ASSERT_TRUE(opened.value()->close());
}

std::filesystem::path index_path(
    const std::filesystem::path& data_directory) {
  return data_directory / "points" /
         std::string(wick::storage::kIndexSnapshotFilename);
}

void append_committed_wal_mutation(
    const std::filesystem::path& data_directory,
    const wick::storage::Mutation& mutation,
    const CollectionConfig& config) {
  const auto path =
      data_directory / config.name /
      std::string(wick::storage::kWalFilename);
  std::ifstream input(path, std::ios::binary);
  ASSERT_TRUE(input);
  input.seekg(
      static_cast<std::streamoff>(wick::wal::kWalFileHeaderBytes));
  std::array<std::byte, wick::wal::kWalRecordHeaderBytes> checkpoint_bytes{};
  input.read(reinterpret_cast<char*>(checkpoint_bytes.data()),
             static_cast<std::streamsize>(checkpoint_bytes.size()));
  ASSERT_TRUE(input);
  auto checkpoint =
      wick::wal::decode_log_record_header(checkpoint_bytes);
  ASSERT_TRUE(checkpoint);

  auto primary =
      wick::storage::encode_mutation_frame(mutation, config);
  ASSERT_TRUE(primary);
  const auto type =
      mutation.type == wick::storage::MutationType::kInsert
          ? wick::wal::LogRecordType::kInsert
          : wick::wal::LogRecordType::kDelete;
  auto wal_mutation = wick::wal::encode_log_record({
      .type = type,
      .lsn = checkpoint.value().lsn + 1U,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = primary.value(),
  });
  auto commit = wick::wal::encode_log_record({
      .type = wick::wal::LogRecordType::kCommit,
      .lsn = checkpoint.value().lsn + 2U,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = {},
  });
  ASSERT_TRUE(wal_mutation);
  ASSERT_TRUE(commit);

  std::ofstream output(path, std::ios::binary | std::ios::app);
  ASSERT_TRUE(output);
  output.write(
      reinterpret_cast<const char*>(wal_mutation.value().data()),
      static_cast<std::streamsize>(wal_mutation.value().size()));
  output.write(reinterpret_cast<const char*>(commit.value().data()),
               static_cast<std::streamsize>(commit.value().size()));
  ASSERT_TRUE(output);
}

TEST(WickServiceTest, CreatesListsAndInspectsCollectionsInNameOrder) {
  WickService service;

  const auto second = service.create_collection(
      CollectionConfig{.name = "zeta", .dimensions = 4,
                       .metric = DistanceMetric::kEuclidean});
  const auto first = service.create_collection(
      CollectionConfig{.name = "alpha", .dimensions = 3,
                       .metric = DistanceMetric::kCosine});
  const auto inspected = service.get_collection("alpha");
  const auto listed = service.list_collections();

  ASSERT_TRUE(second);
  ASSERT_TRUE(first);
  ASSERT_TRUE(inspected);
  ASSERT_EQ(listed.size(), 2U);
  EXPECT_EQ(listed[0].config.name, "alpha");
  EXPECT_EQ(listed[1].config.name, "zeta");
  EXPECT_EQ(inspected.value().config.dimensions, 3U);
  EXPECT_EQ(inspected.value().config.metric, DistanceMetric::kCosine);
  EXPECT_EQ(inspected.value().active_records, 0U);
}

TEST(WickServiceTest, RejectsDuplicateCollectionWithoutReplacingIt) {
  WickService service;
  ASSERT_TRUE(service.create_collection(
      {.name = "papers", .dimensions = 3, .metric = DistanceMetric::kCosine}));

  const auto duplicate = service.create_collection(
      {.name = "papers", .dimensions = 9, .metric = DistanceMetric::kDotProduct});
  const auto inspected = service.get_collection("papers");

  ASSERT_FALSE(duplicate);
  ASSERT_TRUE(inspected);
  EXPECT_EQ(duplicate.error().code, ErrorCode::kCollectionAlreadyExists);
  EXPECT_EQ(inspected.value().config.dimensions, 3U);
  EXPECT_EQ(inspected.value().config.metric, DistanceMetric::kCosine);
}

TEST(WickServiceTest, PropagatesCollectionConfigurationValidation) {
  WickService service;

  const auto invalid = service.create_collection(
      {.name = "../papers", .dimensions = 3, .metric = DistanceMetric::kCosine});

  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().code, ErrorCode::kInvalidArgument);
  EXPECT_TRUE(service.list_collections().empty());
}

TEST(WickServiceTest, ReportsMissingCollectionsAcrossOperations) {
  WickService service;
  constexpr std::array<float, 2> kVector{1.0F, 2.0F};

  const auto inspected = service.get_collection("missing");
  const auto inserted = service.insert("missing", "record", kVector);
  const auto retrieved = service.get_record("missing", "record");
  const auto searched = service.search("missing", kVector, 1);
  const auto record_deleted = service.delete_record("missing", "record");
  const auto collection_deleted = service.delete_collection("missing");

  ASSERT_FALSE(inspected);
  ASSERT_FALSE(inserted);
  ASSERT_FALSE(retrieved);
  ASSERT_FALSE(searched);
  ASSERT_FALSE(record_deleted);
  ASSERT_FALSE(collection_deleted);
  EXPECT_EQ(inspected.error().code, ErrorCode::kCollectionNotFound);
  EXPECT_EQ(inserted.error().code, ErrorCode::kCollectionNotFound);
  EXPECT_EQ(retrieved.error().code, ErrorCode::kCollectionNotFound);
  EXPECT_EQ(searched.error().code, ErrorCode::kCollectionNotFound);
  EXPECT_EQ(record_deleted.error().code, ErrorCode::kCollectionNotFound);
  EXPECT_EQ(collection_deleted.error().code, ErrorCode::kCollectionNotFound);
}

TEST(WickServiceTest, CoordinatesRecordLifecycleAndCollectionStatistics) {
  WickService service;
  ASSERT_TRUE(service.create_collection(
      {.name = "papers", .dimensions = 2, .metric = DistanceMetric::kEuclidean}));
  constexpr std::array<float, 2> kFirst{0.0F, 0.0F};
  constexpr std::array<float, 2> kSecond{2.0F, 2.0F};
  constexpr std::array<float, 2> kQuery{0.1F, 0.1F};

  const auto first = service.insert("papers", "first", kFirst);
  const auto second = service.insert("papers", "second", kSecond);
  const auto retrieved = service.get_record("papers", "first");
  const auto searched = service.search("papers", kQuery, 2);

  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  ASSERT_TRUE(retrieved);
  ASSERT_TRUE(searched);
  EXPECT_EQ(retrieved.value().external_id, "first");
  ASSERT_EQ(searched.value().size(), 2U);
  EXPECT_EQ(searched.value()[0].external_id, "first");

  ASSERT_TRUE(service.delete_record("papers", "first"));
  const auto inspected = service.get_collection("papers");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().active_records, 1U);
  EXPECT_EQ(inspected.value().allocated_records, 2U);
  EXPECT_EQ(inspected.value().tombstone_records, 1U);
  EXPECT_DOUBLE_EQ(inspected.value().tombstone_ratio, 0.5);
}

TEST(WickServiceTest, CoordinatesMetadataInsertionAndFilteredSearch) {
  WickService service;
  ASSERT_TRUE(service.create_collection(
      {.name = "papers", .dimensions = 1,
       .metric = DistanceMetric::kEuclidean}));
  constexpr std::array<float, 1> kBiology{1.0F};
  constexpr std::array<float, 1> kPhysics{0.0F};
  constexpr std::array<float, 1> kQuery{0.0F};
  ASSERT_TRUE(service.insert(
      "papers", "biology", kBiology,
      wick::Metadata{{"field", std::string("biology")}}));
  ASSERT_TRUE(service.insert(
      "papers", "physics", kPhysics,
      wick::Metadata{{"field", std::string("physics")}}));
  const auto filter = wick::FilterExpression::comparison({
      .field = "field",
      .operation = wick::FilterOperator::kEqual,
      .value = std::string("biology"),
  });

  const auto searched = service.search("papers", kQuery, 1, &filter);
  const auto retrieved = service.get_record("papers", "biology");

  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "biology");
  ASSERT_TRUE(retrieved);
  EXPECT_EQ(std::get<std::string>(retrieved.value().metadata.at("field")),
            "biology");
}

TEST(WickServiceTest, AggregatesStatusAndDeletesCollections) {
  WickService service;
  ASSERT_TRUE(service.create_collection(
      {.name = "first", .dimensions = 1, .metric = DistanceMetric::kEuclidean}));
  ASSERT_TRUE(service.create_collection(
      {.name = "second", .dimensions = 1, .metric = DistanceMetric::kDotProduct}));
  constexpr std::array<float, 1> kVector{1.0F};
  ASSERT_TRUE(service.insert("first", "a", kVector));
  ASSERT_TRUE(service.insert("second", "b", kVector));
  ASSERT_TRUE(service.insert("second", "c", kVector));
  ASSERT_TRUE(service.delete_record("second", "b"));

  const auto before = service.status();
  ASSERT_TRUE(service.delete_collection("first"));
  const auto after = service.status();

  EXPECT_EQ(before.collections, 2U);
  EXPECT_EQ(before.active_records, 2U);
  EXPECT_EQ(before.allocated_records, 3U);
  EXPECT_EQ(before.tombstone_records, 1U);
  EXPECT_EQ(before.record_cache.hits, 0U);
  EXPECT_EQ(before.record_cache.misses, 0U);
  EXPECT_DOUBLE_EQ(before.record_cache.hit_rate(), 0.0);
  EXPECT_EQ(after.collections, 1U);
  EXPECT_EQ(after.active_records, 1U);
  EXPECT_EQ(after.allocated_records, 2U);
  EXPECT_EQ(after.tombstone_records, 1U);
}

TEST(WickServiceTest, SerializesConcurrentMutationsPerCollection) {
  constexpr std::size_t kThreadCount = 4;
  constexpr std::size_t kRecordsPerThread = 250;
  WickService service;
  ASSERT_TRUE(service.create_collection(
      {.name = "records", .dimensions = 2, .metric = DistanceMetric::kEuclidean}));
  std::atomic<std::size_t> failures{0};
  std::vector<std::jthread> threads;
  threads.reserve(kThreadCount);

  for (std::size_t thread_index = 0; thread_index < kThreadCount; ++thread_index) {
    threads.emplace_back([&service, &failures, thread_index] {
      for (std::size_t record_index = 0; record_index < kRecordsPerThread; ++record_index) {
        const std::array<float, 2> vector{static_cast<float>(thread_index),
                                          static_cast<float>(record_index)};
        const std::string id = "record-" + std::to_string(thread_index) + "-" +
                               std::to_string(record_index);
        if (!service.insert("records", id, vector)) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }
  threads.clear();

  const auto inspected = service.get_collection("records");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(failures.load(std::memory_order_relaxed), 0U);
  EXPECT_EQ(inspected.value().active_records, kThreadCount * kRecordsPerThread);
}

TEST(WickServiceTest, SearchesHnswDuringInsertAndDeleteStress) {
  constexpr std::size_t kInitialRecords = 96;
  constexpr std::size_t kInsertedRecords = 64;
  constexpr std::size_t kDeletedRecords = 32;
  constexpr std::size_t kReaderCount = 4;
  constexpr std::size_t kSearchesPerReader = 120;
  WickService service;
  ASSERT_TRUE(service.create_collection({
      .name = "points",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = persistent_hnsw_config(),
  }));
  for (std::size_t point = 0; point < kInitialRecords; ++point) {
    const std::array<float, 2> vector{
        static_cast<float>(point), static_cast<float>(point % 7U)};
    ASSERT_TRUE(service.insert(
        "points", "point-" + std::to_string(point), vector,
        wick::Metadata{{"ordinal", static_cast<std::int64_t>(point)}}));
  }

  std::atomic<bool> start{false};
  std::atomic<std::size_t> failures{0};
  std::vector<std::jthread> threads;
  threads.reserve(kReaderCount + 1U);
  for (std::size_t reader = 0; reader < kReaderCount; ++reader) {
    threads.emplace_back([&service, &start, &failures, reader] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t search_index = 0;
           search_index < kSearchesPerReader; ++search_index) {
        const std::array<float, 2> query{
            static_cast<float>((reader + search_index) % 128U),
            static_cast<float>(search_index % 7U)};
        const auto searched = service.search(
            "points", query, 10, nullptr, {.ef_search = 32},
            {.include_vector = true, .include_metadata = true});
        if (!searched) {
          failures.fetch_add(1, std::memory_order_relaxed);
          continue;
        }
        for (const auto& result : searched.value()) {
          if (!result.vector || result.vector->size() != 2U ||
              !result.metadata ||
              !result.metadata->contains("ordinal")) {
            failures.fetch_add(1, std::memory_order_relaxed);
          }
        }
      }
    });
  }
  threads.emplace_back([&service, &start, &failures] {
    while (!start.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    for (std::size_t point = kInitialRecords;
         point < kInitialRecords + kInsertedRecords; ++point) {
      const std::array<float, 2> vector{
          static_cast<float>(point), static_cast<float>(point % 7U)};
      if (!service.insert(
              "points", "point-" + std::to_string(point), vector,
              wick::Metadata{
                  {"ordinal", static_cast<std::int64_t>(point)}})) {
        failures.fetch_add(1, std::memory_order_relaxed);
      }
      if (point < kInitialRecords + kDeletedRecords &&
          !service.delete_record(
              "points", "point-" +
                            std::to_string(point - kInitialRecords))) {
        failures.fetch_add(1, std::memory_order_relaxed);
      }
    }
  });

  start.store(true, std::memory_order_release);
  threads.clear();

  const auto inspected = service.get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(failures.load(std::memory_order_relaxed), 0U);
  EXPECT_EQ(inspected.value().allocated_records,
            kInitialRecords + kInsertedRecords);
  EXPECT_EQ(inspected.value().active_records,
            kInitialRecords + kInsertedRecords - kDeletedRecords);
}

TEST(WickServiceTest, CoordinatesCollectionDeletionWithActiveSearches) {
  constexpr std::size_t kRecordCount = 5'000;
  constexpr std::size_t kReaderCount = 8;
  WickService service;
  ASSERT_TRUE(service.create_collection({
      .name = "records",
      .dimensions = 4,
      .metric = DistanceMetric::kEuclidean,
  }));
  for (std::size_t record = 0; record < kRecordCount; ++record) {
    const std::array<float, 4> vector{
        static_cast<float>(record), static_cast<float>(record % 11U),
        static_cast<float>(record % 17U), static_cast<float>(record % 23U)};
    ASSERT_TRUE(service.insert(
        "records", "record-" + std::to_string(record), vector));
  }

  std::atomic<bool> start{false};
  std::atomic<std::size_t> ready{0};
  std::atomic<std::size_t> failures{0};
  std::vector<std::jthread> readers;
  readers.reserve(kReaderCount);
  for (std::size_t reader = 0; reader < kReaderCount; ++reader) {
    readers.emplace_back([&service, &start, &ready, &failures, reader] {
      ready.fetch_add(1, std::memory_order_release);
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      const std::array<float, 4> query{
          static_cast<float>(reader), 0.0F, 0.0F, 0.0F};
      const auto searched = service.search(
          "records", query, 20, nullptr, {},
          {.include_vector = true, .include_metadata = false});
      if (searched) {
        for (const auto& result : searched.value()) {
          if (!result.vector || result.vector->size() != 4U) {
            failures.fetch_add(1, std::memory_order_relaxed);
          }
        }
      } else if (searched.error().code != ErrorCode::kCollectionNotFound) {
        failures.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  while (ready.load(std::memory_order_acquire) != kReaderCount) {
    std::this_thread::yield();
  }

  start.store(true, std::memory_order_release);
  ASSERT_TRUE(service.delete_collection("records"));
  readers.clear();

  EXPECT_EQ(failures.load(std::memory_order_relaxed), 0U);
  EXPECT_EQ(service.status().collections, 0U);
  const std::array<float, 4> query{};
  const auto after_delete = service.search("records", query, 1);
  ASSERT_FALSE(after_delete);
  EXPECT_EQ(after_delete.error().code, ErrorCode::kCollectionNotFound);
}

TEST(WickServiceTest, CloseCoordinatesWithDurableWriters) {
  constexpr std::size_t kWriterCount = 4;
  constexpr std::size_t kAttemptsPerWriter = 50;
  TempDataDirectory data_directory;
  auto opened = WickService::open(data_directory.path());
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection({
      .name = "records",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
  }));

  std::atomic<bool> start{false};
  std::atomic<std::size_t> attempts{0};
  std::atomic<std::size_t> successes{0};
  std::atomic<std::size_t> unexpected_failures{0};
  std::vector<std::jthread> writers;
  writers.reserve(kWriterCount);
  for (std::size_t writer = 0; writer < kWriterCount; ++writer) {
    writers.emplace_back([&service = *opened.value(), &start, &attempts,
                          &successes, &unexpected_failures, writer] {
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      for (std::size_t index = 0; index < kAttemptsPerWriter; ++index) {
        attempts.fetch_add(1, std::memory_order_release);
        const std::array<float, 2> vector{
            static_cast<float>(writer), static_cast<float>(index)};
        const auto inserted = service.insert(
            "records", "record-" + std::to_string(writer) + "-" +
                           std::to_string(index),
            vector);
        if (inserted) {
          successes.fetch_add(1, std::memory_order_relaxed);
        } else if (inserted.error().code != ErrorCode::kStorageError) {
          unexpected_failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }

  start.store(true, std::memory_order_release);
  while (attempts.load(std::memory_order_acquire) < kWriterCount) {
    std::this_thread::yield();
  }
  ASSERT_TRUE(opened.value()->close());
  writers.clear();

  EXPECT_EQ(unexpected_failures.load(std::memory_order_relaxed), 0U);
  EXPECT_EQ(opened.value()->status().allocated_records,
            successes.load(std::memory_order_relaxed));
  constexpr std::array<float, 2> kRejectedVector{};
  const auto rejected =
      opened.value()->insert("records", "after-close", kRejectedVector);
  ASSERT_FALSE(rejected);
  EXPECT_EQ(rejected.error().code, ErrorCode::kStorageError);
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("records");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().allocated_records,
            successes.load(std::memory_order_relaxed));
}

TEST(WickServiceTest, RestoresPersistentCollectionsAndRecordLifecycle) {
  TempDataDirectory data_directory;
  std::chrono::system_clock::time_point original_created_at;
  {
    auto opened = WickService::open(data_directory.path());
    ASSERT_TRUE(opened);
    const auto initial_status = opened.value()->status();
    EXPECT_TRUE(initial_status.persistent);
    EXPECT_TRUE(initial_status.previous_shutdown_was_clean);
    ASSERT_TRUE(opened.value()->create_collection(
        {.name = "papers", .dimensions = 2, .metric = DistanceMetric::kEuclidean}));
    constexpr std::array<float, 2> kFirst{1.0F, 2.0F};
    constexpr std::array<float, 2> kSecond{3.0F, 4.0F};
    ASSERT_TRUE(opened.value()->insert(
        "papers", "first", kFirst,
        wick::Metadata{
            {"field", std::string("biology")},
            {"peer_reviewed", true},
            {"year", std::int64_t{2026}},
        }));
    ASSERT_TRUE(opened.value()->insert("papers", "second", kSecond));
    const auto first = opened.value()->get_record("papers", "first");
    ASSERT_TRUE(first);
    original_created_at = first.value().created_at;
    ASSERT_TRUE(opened.value()->delete_record("papers", "second"));
    ASSERT_TRUE(opened.value()->flush());
    const auto cache_status = opened.value()->status().record_cache;
    EXPECT_GT(cache_status.hits + cache_status.misses, 0U);
    EXPECT_GE(cache_status.hit_rate(), 0.0);
    EXPECT_LE(cache_status.hit_rate(), 1.0);
    ASSERT_TRUE(opened.value()->close());
  }

  auto reopened = WickService::open(data_directory.path());

  ASSERT_TRUE(reopened);
  EXPECT_TRUE(reopened.value()->status().previous_shutdown_was_clean);
  const auto first = reopened.value()->get_record("papers", "first");
  const auto second = reopened.value()->get_record("papers", "second");
  const auto collection = reopened.value()->get_collection("papers");
  ASSERT_TRUE(first);
  EXPECT_EQ(first.value().vector, (std::vector<float>{1.0F, 2.0F}));
  EXPECT_EQ(first.value().created_at, original_created_at);
  EXPECT_EQ(std::get<std::string>(first.value().metadata.at("field")),
            "biology");
  ASSERT_FALSE(second);
  EXPECT_EQ(second.error().code, ErrorCode::kRecordNotFound);
  ASSERT_TRUE(collection);
  EXPECT_EQ(collection.value().active_records, 1U);
  EXPECT_EQ(collection.value().allocated_records, 2U);
  const auto filter = wick::FilterExpression::comparison({
      .field = "year",
      .operation = wick::FilterOperator::kGreaterThanOrEqual,
      .value = std::int64_t{2025},
  });
  constexpr std::array<float, 2> kQuery{1.0F, 2.0F};
  const auto searched =
      reopened.value()->search("papers", kQuery, 2, &filter);
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "first");

  constexpr std::array<float, 2> kReplacement{5.0F, 6.0F};
  const auto reused_id = reopened.value()->insert("papers", "second", kReplacement);
  ASSERT_FALSE(reused_id);
  EXPECT_EQ(reused_id.error().code, ErrorCode::kDuplicateId);
}

TEST(WickServiceTest, LoadsHnswSnapshotAfterGracefulClose) {
  TempDataDirectory data_directory;
  const auto index_config = persistent_hnsw_config();
  {
    auto opened = WickService::open(data_directory.path());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->create_collection({
        .name = "points",
        .dimensions = 2,
        .metric = DistanceMetric::kEuclidean,
        .index = index_config,
    }));
    for (std::size_t point = 0; point < 100; ++point) {
      const std::array<float, 2> vector{
          static_cast<float>(point), static_cast<float>(point % 7U)};
      ASSERT_TRUE(opened.value()->insert(
          "points", "point-" + std::to_string(point), vector));
    }
    ASSERT_TRUE(opened.value()->delete_record("points", "point-50"));
    ASSERT_TRUE(opened.value()->close());
  }

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  EXPECT_TRUE(std::filesystem::exists(index_path(data_directory.path())));
  const auto inspected = reopened.value()->get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().config.index, index_config);
  EXPECT_EQ(inspected.value().active_records, 99U);
  EXPECT_EQ(inspected.value().allocated_records, 100U);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kLoaded);

  const std::array<float, 2> query{50.0F, 1.0F};
  const auto searched = reopened.value()->search(
      "points", query, 5, nullptr, {.ef_search = 32});
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 5U);
  EXPECT_TRUE(std::ranges::none_of(searched.value(), [](const auto& result) {
    return result.external_id == "point-50";
  }));
}

TEST(WickServiceTest, CompactsTombstonesAndRebuildsHnswDurably) {
  TempDataDirectory data_directory;
  auto opened = WickService::open(data_directory.path());
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection({
      .name = "points",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = persistent_hnsw_config(),
  }));
  const std::string payload(1'000, 'x');
  for (std::size_t point = 0; point < 100; ++point) {
    const std::array<float, 2> vector{
        static_cast<float>(point), 1.0F};
    ASSERT_TRUE(opened.value()->insert(
        "points", "point-" + std::to_string(point), vector,
        wick::Metadata{{"payload", payload}}));
  }
  for (std::size_t point = 0; point < 80; ++point) {
    ASSERT_TRUE(opened.value()->delete_record(
        "points", "point-" + std::to_string(point)));
  }
  auto before = opened.value()->maintenance_stats("points");
  ASSERT_TRUE(before);
  EXPECT_EQ(before.value().active_records, 20U);
  EXPECT_EQ(before.value().allocated_records, 100U);
  EXPECT_EQ(before.value().tombstone_records, 80U);
  EXPECT_DOUBLE_EQ(before.value().tombstone_ratio, 0.8);
  EXPECT_GT(before.value().reclaimable_physical_bytes, 0U);
  const std::array<float, 2> query{99.0F, 1.0F};
  auto searched_before = opened.value()->search("points", query, 1);
  ASSERT_TRUE(searched_before);
  ASSERT_EQ(searched_before.value().size(), 1U);
  EXPECT_EQ(searched_before.value()[0].external_id, "point-99");

  auto compacted = opened.value()->compact_collection("points");

  ASSERT_TRUE(compacted);
  EXPECT_EQ(compacted.value().records_reclaimed, 80U);
  EXPECT_GT(compacted.value().primary_bytes_before,
            compacted.value().primary_bytes_after);
  EXPECT_EQ(compacted.value().primary_bytes_reclaimed,
            compacted.value().primary_bytes_before -
                compacted.value().primary_bytes_after);
  EXPECT_TRUE(compacted.value().index_rebuilt);
  EXPECT_EQ(compacted.value().collection.active_records, 20U);
  EXPECT_EQ(compacted.value().collection.allocated_records, 20U);
  EXPECT_EQ(compacted.value().collection.tombstone_records, 0U);
  auto last = opened.value()->get_record("points", "point-99");
  ASSERT_TRUE(last);
  EXPECT_EQ(last.value().internal_id.value, 19U);
  auto searched_after = opened.value()->search("points", query, 1);
  ASSERT_TRUE(searched_after);
  ASSERT_EQ(searched_after.value().size(), 1U);
  EXPECT_EQ(searched_after.value()[0].external_id, "point-99");
  EXPECT_TRUE(opened.value()->insert(
      "points", "point-0", std::array<float, 2>{0.0F, 1.0F}));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().active_records, 21U);
  EXPECT_EQ(inspected.value().allocated_records, 21U);
  EXPECT_EQ(inspected.value().tombstone_records, 0U);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kLoaded);
  EXPECT_TRUE(reopened.value()->get_record("points", "point-0"));
  auto recovered_search = reopened.value()->search("points", query, 1);
  ASSERT_TRUE(recovered_search);
  ASSERT_EQ(recovered_search.value().size(), 1U);
  EXPECT_EQ(recovered_search.value()[0].external_id, "point-99");
}

TEST(WickServiceTest, CoordinatesCompactionWithConcurrentSearches) {
  TempDataDirectory data_directory;
  auto opened = WickService::open(data_directory.path());
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection({
      .name = "points",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = persistent_hnsw_config(),
  }));
  for (std::size_t point = 0; point < 300; ++point) {
    ASSERT_TRUE(opened.value()->insert(
        "points", "point-" + std::to_string(point),
        std::array<float, 2>{static_cast<float>(point), 1.0F}));
  }
  for (std::size_t point = 0; point < 200; ++point) {
    ASSERT_TRUE(opened.value()->delete_record(
        "points", "point-" + std::to_string(point)));
  }

  std::atomic_bool stop{false};
  std::atomic<std::size_t> searches{0};
  std::atomic<std::size_t> failures{0};
  std::vector<std::jthread> readers;
  for (std::size_t thread = 0; thread < 4; ++thread) {
    readers.emplace_back([&] {
      constexpr std::array<float, 2> kQuery{299.0F, 1.0F};
      while (!stop.load(std::memory_order_acquire)) {
        auto result = opened.value()->search("points", kQuery, 5);
        if (!result || result.value().empty() ||
            result.value()[0].external_id != "point-299") {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
        searches.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  while (searches.load(std::memory_order_acquire) < 20U) {
    std::this_thread::yield();
  }

  auto compacted = opened.value()->compact_collection("points");
  stop.store(true, std::memory_order_release);
  readers.clear();

  ASSERT_TRUE(compacted);
  EXPECT_EQ(failures.load(std::memory_order_relaxed), 0U);
  EXPECT_GT(searches.load(std::memory_order_relaxed), 20U);
  EXPECT_EQ(compacted.value().records_reclaimed, 200U);
  const auto inspected = opened.value()->get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().active_records, 100U);
  EXPECT_EQ(inspected.value().allocated_records, 100U);
  EXPECT_EQ(inspected.value().tombstone_records, 0U);
}

TEST(WickServiceTest, RebuildsAndReplacesMissingHnswSnapshot) {
  TempDataDirectory data_directory;
  create_persistent_hnsw(data_directory.path(), 32);
  ASSERT_TRUE(std::filesystem::remove(index_path(data_directory.path())));

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kRebuilt);
  ASSERT_TRUE(reopened.value()->close());
  EXPECT_TRUE(std::filesystem::exists(index_path(data_directory.path())));

  auto loaded = WickService::open(data_directory.path());
  ASSERT_TRUE(loaded);
  const auto loaded_info = loaded.value()->get_collection("points");
  ASSERT_TRUE(loaded_info);
  EXPECT_EQ(loaded_info.value().index_recovery,
            wick::IndexRecoveryState::kLoaded);
}

TEST(WickServiceTest, RebuildsCorruptHnswSnapshotWithoutChangingRecords) {
  TempDataDirectory data_directory;
  create_persistent_hnsw(data_directory.path(), 32);
  {
    std::fstream snapshot(index_path(data_directory.path()),
                          std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(snapshot);
    snapshot.seekg(-1, std::ios::end);
    char byte = 0;
    snapshot.read(&byte, 1);
    ASSERT_TRUE(snapshot);
    byte ^= 0x01;
    snapshot.seekp(-1, std::ios::end);
    snapshot.write(&byte, 1);
    ASSERT_TRUE(snapshot);
  }

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("points");
  const auto record = reopened.value()->get_record("points", "point-17");
  ASSERT_TRUE(inspected);
  ASSERT_TRUE(record);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kRebuilt);
  EXPECT_EQ(record.value().vector, (std::vector<float>{17.0F, 3.0F}));
  const std::array<float, 2> query{17.0F, 3.0F};
  const auto searched = reopened.value()->search("points", query, 1);
  ASSERT_TRUE(searched);
  EXPECT_EQ(searched.value()[0].external_id, "point-17");
  ASSERT_TRUE(reopened.value()->close());

  auto repaired = WickService::open(data_directory.path());
  ASSERT_TRUE(repaired);
  const auto repaired_info = repaired.value()->get_collection("points");
  ASSERT_TRUE(repaired_info);
  EXPECT_EQ(repaired_info.value().index_recovery,
            wick::IndexRecoveryState::kLoaded);
}

TEST(WickServiceTest, RebuildsSnapshotMadeStaleByLaterMutation) {
  TempDataDirectory data_directory;
  create_persistent_hnsw(data_directory.path(), 16);
  auto storage =
      wick::storage::StorageEngine::open(data_directory.path());
  ASSERT_TRUE(storage);
  ASSERT_TRUE(storage.value()->append_insert(
      "points", "late-point", std::array<float, 2>{99.0F, 1.0F}));
  ASSERT_TRUE(storage.value()->close());
  storage.value().reset();

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("points");
  const auto late = reopened.value()->get_record("points", "late-point");
  ASSERT_TRUE(inspected);
  ASSERT_TRUE(late);
  EXPECT_EQ(inspected.value().allocated_records, 17U);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kRebuilt);
}

TEST(WickServiceTest, RebuildsHnswAfterWalRedo) {
  TempDataDirectory data_directory;
  create_persistent_hnsw(data_directory.path(), 16);
  const CollectionConfig config{
      .name = "points",
      .dimensions = 2,
      .metric = DistanceMetric::kEuclidean,
      .index = persistent_hnsw_config(),
  };
  append_committed_wal_mutation(
      data_directory.path(),
      {
          .type = wick::storage::MutationType::kInsert,
          .external_id = "recovered-point",
          .vector = {99.0F, 1.0F},
          .sequence = 17,
          .created_at = std::chrono::system_clock::time_point{
              std::chrono::milliseconds{1'700'000'000'123}},
          .metadata = {{"source", std::string("wal")}},
      },
      config);
  ASSERT_TRUE(std::filesystem::remove(
      data_directory.path() / ".clean-shutdown"));

  auto reopened = WickService::open(data_directory.path());

  ASSERT_TRUE(reopened);
  const auto inspected = reopened.value()->get_collection("points");
  const auto recovered =
      reopened.value()->get_record("points", "recovered-point");
  ASSERT_TRUE(inspected);
  ASSERT_TRUE(recovered);
  EXPECT_EQ(inspected.value().allocated_records, 17U);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kRebuilt);
  EXPECT_EQ(recovered.value().vector,
            (std::vector<float>{99.0F, 1.0F}));
  EXPECT_EQ(std::get<std::string>(
                recovered.value().metadata.at("source")),
            "wal");
  const auto searched = reopened.value()->search(
      "points", std::array<float, 2>{99.0F, 1.0F}, 1);
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched.value().size(), 1U);
  EXPECT_EQ(searched.value()[0].external_id, "recovered-point");
}

TEST(WickServiceTest, RemovesAbandonedTemporarySnapshotAndKeepsValidIndex) {
  TempDataDirectory data_directory;
  create_persistent_hnsw(data_directory.path(), 16);
  const auto temporary =
      data_directory.path() / "points" /
      std::string(wick::storage::kIndexSnapshotTemporaryFilename);
  {
    std::ofstream file(temporary, std::ios::binary);
    ASSERT_TRUE(file);
    file << "incomplete";
  }

  auto reopened = WickService::open(data_directory.path());
  ASSERT_TRUE(reopened);
  EXPECT_FALSE(std::filesystem::exists(temporary));
  const auto inspected = reopened.value()->get_collection("points");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected.value().index_recovery,
            wick::IndexRecoveryState::kLoaded);
}

TEST(WickServiceTest, DoesNotCreateSnapshotForExactCollections) {
  TempDataDirectory data_directory;
  {
    auto opened = WickService::open(data_directory.path());
    ASSERT_TRUE(opened);
    ASSERT_TRUE(opened.value()->create_collection({
        .name = "exact",
        .dimensions = 2,
        .metric = DistanceMetric::kEuclidean,
    }));
    ASSERT_TRUE(opened.value()->insert(
        "exact", "point", std::array<float, 2>{1.0F, 2.0F}));
    ASSERT_TRUE(opened.value()->close());
  }

  EXPECT_FALSE(std::filesystem::exists(
      data_directory.path() / "exact" /
      std::string(wick::storage::kIndexSnapshotFilename)));
}

TEST(WickServiceTest, RejectsSemanticallyInvalidMutationHistory) {
  TempDataDirectory data_directory;
  auto storage = wick::storage::StorageEngine::open(data_directory.path());
  ASSERT_TRUE(storage);
  ASSERT_TRUE(storage.value()->create_collection(
      {.name = "papers", .dimensions = 2, .metric = DistanceMetric::kEuclidean}));
  ASSERT_TRUE(storage.value()->append_delete("papers", "never-inserted"));
  ASSERT_TRUE(storage.value()->close());
  storage.value().reset();

  const auto opened = WickService::open(data_directory.path());

  ASSERT_FALSE(opened);
  EXPECT_EQ(opened.error().code, ErrorCode::kCorruptionDetected);
}

}  // namespace
