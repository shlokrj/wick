#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include <unistd.h>

#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/metadata.hpp"
#include "wick/storage/page.hpp"
#include "wick/storage/paged_file.hpp"
#include "wick/storage/storage_engine.hpp"
#include "wick/vector/distance.hpp"
#include "wick/wal/log_record.hpp"

namespace {

class StorageEngineTest : public ::testing::Test {
 protected:
  StorageEngineTest()
      : data_directory_(
            std::filesystem::temp_directory_path() /
            ("wick-storage-test-" + std::to_string(::getpid()) + "-" +
             std::to_string(next_directory_.fetch_add(1)))) {}

  ~StorageEngineTest() override {
    std::error_code error;
    std::filesystem::remove_all(data_directory_, error);
  }

  [[nodiscard]] wick::CollectionConfig config() const {
    return {
        .name = "documents",
        .dimensions = 3,
        .metric = wick::vector::DistanceMetric::kCosine,
    };
  }

  [[nodiscard]] std::filesystem::path records_path() const {
    return data_directory_ / "documents" / "records.dat";
  }

  [[nodiscard]] std::filesystem::path manifest_path() const {
    return data_directory_ / "documents" / "manifest.json";
  }

  [[nodiscard]] std::filesystem::path wal_path() const {
    return data_directory_ / "documents" /
           std::string(wick::storage::kWalFilename);
  }

  static std::atomic<std::uint64_t> next_directory_;
  std::filesystem::path data_directory_;
};

std::atomic<std::uint64_t> StorageEngineTest::next_directory_{0};

std::vector<std::byte> read_binary_file(
    const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file);
  const auto size = std::filesystem::file_size(path);
  std::vector<std::byte> bytes(static_cast<std::size_t>(size));
  file.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  EXPECT_TRUE(file);
  return bytes;
}

void append_binary_file(const std::filesystem::path& path,
                        std::span<const std::byte> bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::app);
  ASSERT_TRUE(file);
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  ASSERT_TRUE(file);
}

void append_paged_file(const std::filesystem::path& path,
                       std::span<const std::byte> bytes) {
  auto file = wick::storage::PagedFile::open(
      path, 2, wick::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(file);
  ASSERT_TRUE(file.value()->append(bytes));
  ASSERT_TRUE(file.value()->flush());
}

std::uint64_t paged_file_size(const std::filesystem::path& path) {
  auto file = wick::storage::PagedFile::open(
      path, 2, wick::storage::PageFileMode::kOpenExisting);
  EXPECT_TRUE(file);
  return file ? file.value()->size() : 0;
}

void truncate_paged_file(const std::filesystem::path& path,
                         std::uint64_t size) {
  auto file = wick::storage::PagedFile::open(
      path, 2, wick::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(file);
  ASSERT_TRUE(file.value()->truncate(size));
}

std::vector<std::byte> read_paged_file(
    const std::filesystem::path& path) {
  auto file = wick::storage::PagedFile::open(
      path, 2, wick::storage::PageFileMode::kOpenExisting);
  EXPECT_TRUE(file);
  if (!file) {
    return {};
  }
  std::vector<std::byte> bytes(
      static_cast<std::size_t>(file.value()->size()));
  auto read = file.value()->read_at_most(bytes, 0);
  EXPECT_TRUE(read);
  EXPECT_EQ(read ? read.value() : 0, bytes.size());
  return bytes;
}

void overwrite_binary_file(const std::filesystem::path& path,
                           std::span<const std::byte> bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  ASSERT_TRUE(file);
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  ASSERT_TRUE(file);
}

void copy_directory(const std::filesystem::path& source,
                    const std::filesystem::path& destination) {
  std::error_code error;
  std::filesystem::copy(
      source, destination,
      std::filesystem::copy_options::recursive, error);
  ASSERT_FALSE(error);
}

wick::wal::LogRecord read_checkpoint(
    const std::filesystem::path& path) {
  const auto bytes = read_binary_file(path);
  EXPECT_EQ(bytes.size(), wick::wal::kWalFileHeaderBytes +
                              wick::wal::kWalRecordHeaderBytes);
  if (bytes.size() < wick::wal::kWalFileHeaderBytes +
                         wick::wal::kWalRecordHeaderBytes) {
    return {};
  }
  const auto record_bytes =
      std::span(bytes).subspan(wick::wal::kWalFileHeaderBytes);
  auto header = wick::wal::decode_log_record_header(
      record_bytes.first(wick::wal::kWalRecordHeaderBytes));
  EXPECT_TRUE(header);
  if (!header) {
    return {};
  }
  auto record = wick::wal::decode_log_record(
      header.value(),
      record_bytes.first(wick::wal::kWalRecordHeaderBytes),
      record_bytes.subspan(wick::wal::kWalRecordHeaderBytes));
  EXPECT_TRUE(record);
  if (!record) {
    return {};
  }
  return std::move(record).value();
}

struct EncodedWalTransaction {
  std::vector<std::byte> mutation;
  std::vector<std::byte> commit;
};

EncodedWalTransaction encode_wal_transaction(
    const wick::storage::Mutation& mutation,
    const wick::CollectionConfig& config, std::uint64_t first_lsn) {
  auto primary =
      wick::storage::encode_mutation_frame(mutation, config);
  EXPECT_TRUE(primary);
  if (!primary) {
    return {};
  }
  const auto type =
      mutation.type == wick::storage::MutationType::kInsert
          ? wick::wal::LogRecordType::kInsert
          : wick::wal::LogRecordType::kDelete;
  auto wal_mutation = wick::wal::encode_log_record({
      .type = type,
      .lsn = first_lsn,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = primary.value(),
  });
  auto commit = wick::wal::encode_log_record({
      .type = wick::wal::LogRecordType::kCommit,
      .lsn = first_lsn + 1U,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = {},
  });
  EXPECT_TRUE(wal_mutation);
  EXPECT_TRUE(commit);
  if (!wal_mutation || !commit) {
    return {};
  }
  return {
      .mutation = std::move(wal_mutation).value(),
      .commit = std::move(commit).value(),
  };
}

TEST_F(StorageEngineTest, PersistsAndReloadsCollectionMutations) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  EXPECT_TRUE(opened.value()->previous_shutdown_was_clean());
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F},
                                            wick::Metadata{
                                                {"field", std::string("biology")},
                                                {"year", std::int64_t{2026}},
                                            }));
  ASSERT_TRUE(opened.value()->append_insert("documents", "second",
                                            std::vector<float>{0.0F, 1.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->append_delete("documents", "second"));
  ASSERT_TRUE(opened.value()->close());
  EXPECT_TRUE(std::filesystem::exists(data_directory_ / ".clean-shutdown"));

  auto reopened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  EXPECT_TRUE(reopened.value()->previous_shutdown_was_clean());
  const auto loaded = reopened.value()->take_loaded_collections();

  ASSERT_EQ(loaded.size(), 1U);
  EXPECT_EQ(loaded[0].config.name, "documents");
  ASSERT_EQ(loaded[0].mutations.size(), 3U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "first");
  EXPECT_EQ(loaded[0].mutations[0].sequence, 1U);
  EXPECT_EQ(std::get<std::string>(
                loaded[0].mutations[0].metadata.at("field")),
            "biology");
  EXPECT_EQ(loaded[0].mutations[1].external_id, "second");
  EXPECT_EQ(loaded[0].mutations[1].sequence, 2U);
  EXPECT_EQ(loaded[0].mutations[2].type, wick::storage::MutationType::kDelete);
  EXPECT_EQ(loaded[0].mutations[2].sequence, 3U);
  EXPECT_FALSE(std::filesystem::exists(data_directory_ / ".clean-shutdown"));
}

TEST_F(StorageEngineTest, PersistsHnswConfiguration) {
  auto hnsw = config();
  hnsw.index = {
      .type = wick::index::IndexType::kHnsw,
      .hnsw =
          {
              .m = 12,
              .ef_construction = 96,
              .ef_search = 40,
              .seed = 9'001,
          },
  };
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(hnsw));
  ASSERT_TRUE(opened.value()->close());

  auto reopened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  const auto loaded = reopened.value()->take_loaded_collections();

  ASSERT_EQ(loaded.size(), 1U);
  EXPECT_EQ(loaded[0].config, hnsw);
}

TEST_F(StorageEngineTest, CreatesAndCheckpointsWalFiles) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  const auto initial = read_checkpoint(wal_path());
  EXPECT_EQ(initial.type, wick::wal::LogRecordType::kCheckpoint);
  EXPECT_EQ(initial.lsn, 1U);
  EXPECT_EQ(initial.mutation_sequence, 0U);

  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "first", std::vector<float>{1.0F, 0.0F, 0.0F}));
  EXPECT_GT(std::filesystem::file_size(wal_path()),
            wick::wal::kWalFileHeaderBytes +
                wick::wal::kWalRecordHeaderBytes);
  ASSERT_TRUE(opened.value()->flush());

  const auto flushed = read_checkpoint(wal_path());
  EXPECT_EQ(flushed.type, wick::wal::LogRecordType::kCheckpoint);
  EXPECT_EQ(flushed.lsn, 4U);
  EXPECT_EQ(flushed.mutation_sequence, 1U);
}

TEST_F(StorageEngineTest, MigratesACollectionWithoutWal) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "legacy", std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  ASSERT_TRUE(std::filesystem::remove(wal_path()));

  auto migrated = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(migrated);
  const auto loaded = migrated.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "legacy");
  const auto checkpoint = read_checkpoint(wal_path());
  EXPECT_EQ(checkpoint.lsn, 1U);
  EXPECT_EQ(checkpoint.mutation_sequence, 1U);
}

TEST_F(StorageEngineTest, MigratesLegacyRecordStreamToPages) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "legacy-file",
      std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();

  const auto logical_records = read_paged_file(records_path());
  overwrite_binary_file(records_path(), logical_records);
  ASSERT_EQ(std::filesystem::file_size(records_path()),
            logical_records.size());

  auto migrated = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(migrated);
  const auto loaded = migrated.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "legacy-file");
  const auto physical = read_binary_file(records_path());
  ASSERT_GE(physical.size(), wick::storage::kPageMagic.size());
  EXPECT_TRUE(std::ranges::equal(
      std::span(physical).first(wick::storage::kPageMagic.size()),
      wick::storage::kPageMagic));
}

TEST_F(StorageEngineTest, PersistsMutationAcrossPageBoundaries) {
  auto wide = config();
  wide.dimensions = 5'000;
  std::vector<float> vector(wide.dimensions, 1.0F);
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(wide));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "wide", vector,
      wick::Metadata{{"source", std::string("multi-page")}}));
  ASSERT_TRUE(opened.value()->close());
  EXPECT_GE(std::filesystem::file_size(records_path()),
            2U * wick::storage::kPageSize);

  auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  const auto loaded = reopened.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].vector, vector);
  EXPECT_EQ(std::get<std::string>(
                loaded[0].mutations[0].metadata.at("source")),
            "multi-page");
}

TEST_F(StorageEngineTest, ExposesPerCollectionRecordCacheMetrics) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "cached",
      std::vector<float>{1.0F, 0.0F, 0.0F}));

  auto metrics =
      opened.value()->record_cache_metrics("documents");
  auto missing = opened.value()->record_cache_metrics("missing");

  ASSERT_TRUE(metrics);
  EXPECT_GT(metrics.value().hits + metrics.value().misses, 0U);
  EXPECT_GE(metrics.value().hit_rate(), 0.0);
  EXPECT_LE(metrics.value().hit_rate(), 1.0);
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().code,
            wick::ErrorCode::kCollectionNotFound);
}

TEST_F(StorageEngineTest, EstimatesCompactedPrimaryStorageExactly) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  const std::string payload(4'000, 'x');
  const auto created_at = std::chrono::system_clock::now();
  for (std::size_t index = 0; index < 10; ++index) {
    ASSERT_TRUE(opened.value()->append_insert(
        "documents", "record-" + std::to_string(index),
        std::vector<float>{1.0F, 0.0F, 0.0F},
        wick::Metadata{{"payload", payload}}, created_at));
  }
  for (std::size_t index = 0; index < 9; ++index) {
    ASSERT_TRUE(opened.value()->append_delete(
        "documents", "record-" + std::to_string(index)));
  }
  const std::vector<wick::Record> active{
      {
          .internal_id = wick::InternalId{9},
          .external_id = "record-9",
          .vector = {1.0F, 0.0F, 0.0F},
          .metadata = {{"payload", payload}},
          .created_at = created_at,
      },
  };

  auto stats =
      opened.value()->maintenance_stats("documents", active);

  ASSERT_TRUE(stats);
  EXPECT_EQ(stats.value().primary_physical_bytes,
            std::filesystem::file_size(records_path()));
  EXPECT_GT(stats.value().primary_physical_bytes,
            stats.value().compacted_physical_bytes);
  EXPECT_EQ(stats.value().reclaimable_physical_bytes,
            stats.value().primary_physical_bytes -
                stats.value().compacted_physical_bytes);
  EXPECT_EQ(stats.value().compacted_physical_bytes,
            wick::storage::kPageSize);
}

TEST_F(StorageEngineTest, CompactsRecordsWalAndHnswSnapshotAtomically) {
  auto hnsw = config();
  hnsw.index = {
      .type = wick::index::IndexType::kHnsw,
      .hnsw =
          {
              .m = 4,
              .ef_construction = 16,
              .ef_search = 8,
              .seed = 90210,
          },
  };
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(hnsw));
  const std::string payload(4'000, 'x');
  const auto created_at = std::chrono::system_clock::time_point{
      std::chrono::milliseconds{1'700'000'000'000}};
  for (std::size_t index = 0; index < 10; ++index) {
    ASSERT_TRUE(opened.value()->append_insert(
        "documents", "record-" + std::to_string(index),
        std::vector<float>{1.0F, static_cast<float>(index), 0.0F},
        wick::Metadata{{"payload", payload}}, created_at));
  }
  for (std::size_t index = 0; index < 9; ++index) {
    ASSERT_TRUE(opened.value()->append_delete(
        "documents", "record-" + std::to_string(index)));
  }
  auto rebuilt = wick::Collection::create(hnsw);
  ASSERT_TRUE(rebuilt);
  ASSERT_TRUE(rebuilt.value().insert(
      "record-9", std::vector<float>{1.0F, 9.0F, 0.0F},
      wick::Metadata{{"payload", payload}}, created_at));
  const auto active = rebuilt.value().active_records();

  auto compacted = opened.value()->compact_collection(
      "documents", active, rebuilt.value());

  ASSERT_TRUE(compacted);
  EXPECT_GT(compacted.value().primary_bytes_before,
            compacted.value().primary_bytes_after);
  EXPECT_EQ(compacted.value().primary_bytes_after,
            wick::storage::kPageSize);
  EXPECT_EQ(compacted.value().primary_bytes_reclaimed,
            compacted.value().primary_bytes_before -
                compacted.value().primary_bytes_after);
  EXPECT_TRUE(std::filesystem::exists(
      data_directory_ / "documents" /
      std::string(wick::storage::kIndexSnapshotFilename)));
  const auto checkpoint = read_checkpoint(wal_path());
  EXPECT_EQ(checkpoint.mutation_sequence, 1U);
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "record-10",
      std::vector<float>{1.0F, 10.0F, 0.0F}, {}, created_at));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();

  auto reopened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  const auto loaded = reopened.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 2U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "record-9");
  EXPECT_EQ(loaded[0].mutations[0].sequence, 1U);
  EXPECT_EQ(loaded[0].mutations[1].external_id, "record-10");
  EXPECT_EQ(loaded[0].mutations[1].sequence, 2U);
}

TEST_F(StorageEngineTest, RedoesCommittedInsertAndRemainsIdempotent) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "recovered",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .created_at = std::chrono::system_clock::time_point{
          std::chrono::milliseconds{1'700'000'000'123}},
      .metadata = {{"source", std::string("wal")}},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);
  append_binary_file(wal_path(), transaction.commit);
  ASSERT_TRUE(
      std::filesystem::remove(data_directory_ / ".clean-shutdown"));

  auto recovered = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(recovered);
  EXPECT_FALSE(recovered.value()->previous_shutdown_was_clean());
  const auto loaded = recovered.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "recovered");
  EXPECT_EQ(loaded[0].mutations[0].metadata, mutation.metadata);
  const auto recovered_primary_size = paged_file_size(records_path());
  ASSERT_TRUE(recovered.value()->close());
  recovered.value().reset();

  auto repeated = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(repeated);
  ASSERT_EQ(repeated.value()
                ->take_loaded_collections()
                .at(0)
                .mutations.size(),
            1U);
  EXPECT_EQ(paged_file_size(records_path()),
            recovered_primary_size);
}

TEST_F(StorageEngineTest, SkipsCommittedMutationAlreadyInPrimary) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "already-applied",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);
  append_binary_file(wal_path(), transaction.commit);
  auto primary =
      wick::storage::encode_mutation_frame(mutation, config());
  ASSERT_TRUE(primary);
  append_paged_file(records_path(), primary.value());
  const auto primary_size = paged_file_size(records_path());

  auto recovered = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  ASSERT_EQ(recovered.value()
                ->take_loaded_collections()
                .at(0)
                .mutations.size(),
            1U);
  EXPECT_EQ(paged_file_size(records_path()), primary_size);
}

TEST_F(StorageEngineTest, RejectsPrimaryMutationThatDiffersFromWal) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation logged{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "logged",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const wick::storage::Mutation primary_mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "different",
      .vector = {0.0F, 1.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(logged, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);
  append_binary_file(wal_path(), transaction.commit);
  auto primary =
      wick::storage::encode_mutation_frame(primary_mutation, config());
  ASSERT_TRUE(primary);
  append_paged_file(records_path(), primary.value());

  const auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(recovered);
  EXPECT_EQ(recovered.error().code,
            wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, IgnoresAndRemovesUncommittedMutation) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint_size = std::filesystem::file_size(wal_path());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "uncommitted",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);

  auto recovered = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  EXPECT_TRUE(recovered.value()
                  ->take_loaded_collections()
                  .at(0)
                  .mutations.empty());
  EXPECT_EQ(std::filesystem::file_size(wal_path()), checkpoint_size);
  EXPECT_EQ(paged_file_size(records_path()),
            wick::storage::kRecordsFileHeaderBytes);
}

TEST_F(StorageEngineTest, RedoesCommittedDelete) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "deleted-after-crash",
      std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kDelete,
      .external_id = "deleted-after-crash",
      .vector = {},
      .sequence = 2,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);
  append_binary_file(wal_path(), transaction.commit);

  auto recovered = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  const auto loaded = recovered.value()->take_loaded_collections();
  ASSERT_EQ(loaded.at(0).mutations.size(), 2U);
  EXPECT_EQ(loaded[0].mutations[1].type,
            wick::storage::MutationType::kDelete);
  EXPECT_EQ(loaded[0].mutations[1].external_id,
            "deleted-after-crash");
}

TEST_F(StorageEngineTest, TruncatesIncompleteWalTailAndPendingMutation) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint_size = std::filesystem::file_size(wal_path());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "torn",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(wal_path(), transaction.mutation);
  append_binary_file(
      wal_path(),
      std::span(transaction.commit).first(
          wick::wal::kWalRecordHeaderBytes - 1U));

  auto recovered = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  EXPECT_TRUE(recovered.value()
                  ->take_loaded_collections()
                  .at(0)
                  .mutations.empty());
  EXPECT_EQ(std::filesystem::file_size(wal_path()), checkpoint_size);
}

TEST_F(StorageEngineTest, TruncatesIncompleteWalMutationPayload) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint_size = std::filesystem::file_size(wal_path());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "torn-payload",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  append_binary_file(
      wal_path(), std::span(transaction.mutation).first(
                      transaction.mutation.size() - 1U));

  auto recovered = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  EXPECT_TRUE(recovered.value()
                  ->take_loaded_collections()
                  .at(0)
                  .mutations.empty());
  EXPECT_EQ(std::filesystem::file_size(wal_path()), checkpoint_size);
}

TEST_F(StorageEngineTest, RejectsCompleteWalChecksumCorruption) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "corrupt",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 1U);
  transaction.mutation.back() ^= std::byte{0x01};
  append_binary_file(wal_path(), transaction.mutation);

  const auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(recovered);
  EXPECT_EQ(recovered.error().code,
            wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsNoncontiguousWalLsn) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  const auto checkpoint = read_checkpoint(wal_path());
  const wick::storage::Mutation mutation{
      .type = wick::storage::MutationType::kInsert,
      .external_id = "gap",
      .vector = {1.0F, 0.0F, 0.0F},
      .sequence = 1,
      .metadata = {},
  };
  const auto transaction =
      encode_wal_transaction(mutation, config(), checkpoint.lsn + 2U);
  append_binary_file(wal_path(), transaction.mutation);

  const auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(recovered);
  EXPECT_EQ(recovered.error().code,
            wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, TruncatesAnIncompleteFinalFrame) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  const auto valid_size = paged_file_size(records_path());
  const std::byte incomplete_header[]{
      std::byte{'R'}, std::byte{'E'}, std::byte{'C'}};
  append_paged_file(records_path(), incomplete_header);

  auto reopened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  ASSERT_EQ(reopened.value()->take_loaded_collections().at(0).mutations.size(), 1U);
  EXPECT_EQ(paged_file_size(records_path()), valid_size);
}

TEST_F(StorageEngineTest, RejectsChecksumCorruptionInACompleteFrame) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());

  {
    std::fstream records(records_path(), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(records);
    records.seekg(-1, std::ios::end);
    char byte = 0;
    records.read(&byte, 1);
    ASSERT_TRUE(records);
    byte ^= 0x01;
    records.seekp(-1, std::ios::end);
    records.write(&byte, 1);
    ASSERT_TRUE(records);
  }

  const auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsMalformedRecordsHeader) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());

  {
    std::fstream records(records_path(), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(records);
    records.put('X');
    ASSERT_TRUE(records);
  }

  const auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsMalformedMutationFrameHeader) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());

  {
    std::fstream records(records_path(), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(records);
    records.seekp(static_cast<std::streamoff>(wick::storage::kRecordsFileHeaderBytes));
    records.put('X');
    ASSERT_TRUE(records);
  }

  const auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsPrimaryTruncationCoveredByCheckpoint) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  const auto complete_size = paged_file_size(records_path());
  ASSERT_GT(complete_size, wick::storage::kRecordsFileHeaderBytes);
  truncate_paged_file(records_path(), complete_size - 1U);

  auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, wick::ErrorCode::kCorruptionDetected);
  EXPECT_EQ(paged_file_size(records_path()),
            wick::storage::kRecordsFileHeaderBytes);
}

TEST_F(StorageEngineTest, RejectsMalformedManifest) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());

  {
    std::ofstream manifest(manifest_path(), std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(manifest);
    manifest << "{not-json";
    ASSERT_TRUE(manifest);
  }

  const auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, wick::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, DeletesCollectionStorageDurably) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->delete_collection("documents"));
  EXPECT_FALSE(std::filesystem::exists(data_directory_ / "documents"));
  ASSERT_TRUE(opened.value()->close());

  auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  EXPECT_TRUE(reopened.value()->take_loaded_collections().empty());
}

TEST_F(StorageEngineTest, RemovesIncompleteCompactionBuildAtStartup) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "kept",
      std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();
  const auto building =
      data_directory_ /
      (std::string(wick::storage::kCompactionBuildingPrefix) +
       "documents");
  copy_directory(data_directory_ / "documents", building);
  ASSERT_TRUE(std::filesystem::remove(building / "records.dat"));

  auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  ASSERT_FALSE(std::filesystem::exists(building));
  const auto loaded = recovered.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "kept");
}

TEST_F(StorageEngineTest, RestoresCompactionBackupAtStartup) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "restored",
      std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();
  const auto backup =
      data_directory_ /
      (std::string(wick::storage::kCompactionBackupPrefix) +
       "documents");
  std::filesystem::rename(data_directory_ / "documents", backup);

  auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  ASSERT_TRUE(std::filesystem::exists(
      data_directory_ / "documents"));
  ASSERT_FALSE(std::filesystem::exists(backup));
  const auto loaded = recovered.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "restored");
}

TEST_F(StorageEngineTest, PromotesReadyCompactionAtStartup) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert(
      "documents", "promoted",
      std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  opened.value().reset();
  const auto final = data_directory_ / "documents";
  const auto ready =
      data_directory_ /
      (std::string(wick::storage::kCompactionReadyPrefix) +
       "documents");
  const auto backup =
      data_directory_ /
      (std::string(wick::storage::kCompactionBackupPrefix) +
       "documents");
  copy_directory(final, ready);
  std::filesystem::rename(final, backup);

  auto recovered =
      wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(recovered);
  ASSERT_TRUE(std::filesystem::exists(final));
  ASSERT_FALSE(std::filesystem::exists(ready));
  ASSERT_FALSE(std::filesystem::exists(backup));
  const auto loaded = recovered.value()->take_loaded_collections();
  ASSERT_EQ(loaded.size(), 1U);
  ASSERT_EQ(loaded[0].mutations.size(), 1U);
  EXPECT_EQ(loaded[0].mutations[0].external_id, "promoted");
}

TEST_F(StorageEngineTest, ReportsAnAbsentCleanShutdownMarker) {
  auto opened = wick::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  ASSERT_TRUE(std::filesystem::remove(data_directory_ / ".clean-shutdown"));

  auto reopened = wick::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  EXPECT_FALSE(reopened.value()->previous_shutdown_was_clean());
}

}  // namespace
