#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include <unistd.h>

#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/index/index_config.hpp"
#include "rune/metadata.hpp"
#include "rune/storage/storage_engine.hpp"
#include "rune/vector/distance.hpp"

namespace {

class StorageEngineTest : public ::testing::Test {
 protected:
  StorageEngineTest()
      : data_directory_(
            std::filesystem::temp_directory_path() /
            ("rune-storage-test-" + std::to_string(::getpid()) + "-" +
             std::to_string(next_directory_.fetch_add(1)))) {}

  ~StorageEngineTest() override {
    std::error_code error;
    std::filesystem::remove_all(data_directory_, error);
  }

  [[nodiscard]] rune::CollectionConfig config() const {
    return {
        .name = "documents",
        .dimensions = 3,
        .metric = rune::vector::DistanceMetric::kCosine,
    };
  }

  [[nodiscard]] std::filesystem::path records_path() const {
    return data_directory_ / "documents" / "records.dat";
  }

  [[nodiscard]] std::filesystem::path manifest_path() const {
    return data_directory_ / "documents" / "manifest.json";
  }

  static std::atomic<std::uint64_t> next_directory_;
  std::filesystem::path data_directory_;
};

std::atomic<std::uint64_t> StorageEngineTest::next_directory_{0};

TEST_F(StorageEngineTest, PersistsAndReloadsCollectionMutations) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  EXPECT_TRUE(opened.value()->previous_shutdown_was_clean());
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F},
                                            rune::Metadata{
                                                {"field", std::string("biology")},
                                                {"year", std::int64_t{2026}},
                                            }));
  ASSERT_TRUE(opened.value()->append_insert("documents", "second",
                                            std::vector<float>{0.0F, 1.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->append_delete("documents", "second"));
  ASSERT_TRUE(opened.value()->close());
  EXPECT_TRUE(std::filesystem::exists(data_directory_ / ".clean-shutdown"));

  auto reopened = rune::storage::StorageEngine::open(data_directory_);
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
  EXPECT_EQ(loaded[0].mutations[2].type, rune::storage::MutationType::kDelete);
  EXPECT_EQ(loaded[0].mutations[2].sequence, 3U);
  EXPECT_FALSE(std::filesystem::exists(data_directory_ / ".clean-shutdown"));
}

TEST_F(StorageEngineTest, PersistsHnswConfiguration) {
  auto hnsw = config();
  hnsw.index = {
      .type = rune::index::IndexType::kHnsw,
      .hnsw =
          {
              .m = 12,
              .ef_construction = 96,
              .ef_search = 40,
              .seed = 9'001,
          },
  };
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(hnsw));
  ASSERT_TRUE(opened.value()->close());

  auto reopened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  const auto loaded = reopened.value()->take_loaded_collections();

  ASSERT_EQ(loaded.size(), 1U);
  EXPECT_EQ(loaded[0].config, hnsw);
}

TEST_F(StorageEngineTest, TruncatesAnIncompleteFinalFrame) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  const auto valid_size = std::filesystem::file_size(records_path());

  {
    std::ofstream records(records_path(), std::ios::binary | std::ios::app);
    ASSERT_TRUE(records);
    const std::byte incomplete_header[]{std::byte{'R'}, std::byte{'E'}, std::byte{'C'}};
    records.write(reinterpret_cast<const char*>(incomplete_header),
                  sizeof(incomplete_header));
    ASSERT_TRUE(records);
  }

  auto reopened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(reopened);
  ASSERT_EQ(reopened.value()->take_loaded_collections().at(0).mutations.size(), 1U);
  EXPECT_EQ(std::filesystem::file_size(records_path()), valid_size);
}

TEST_F(StorageEngineTest, RejectsChecksumCorruptionInACompleteFrame) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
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

  const auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, rune::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsMalformedRecordsHeader) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());

  {
    std::fstream records(records_path(), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(records);
    records.put('X');
    ASSERT_TRUE(records);
  }

  const auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, rune::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, RejectsMalformedMutationFrameHeader) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());

  {
    std::fstream records(records_path(), std::ios::binary | std::ios::in | std::ios::out);
    ASSERT_TRUE(records);
    records.seekp(static_cast<std::streamoff>(rune::storage::kRecordsFileHeaderBytes));
    records.put('X');
    ASSERT_TRUE(records);
  }

  const auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, rune::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, TruncatesAnIncompleteFinalPayload) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->append_insert("documents", "first",
                                            std::vector<float>{1.0F, 0.0F, 0.0F}));
  ASSERT_TRUE(opened.value()->close());
  const auto complete_size = std::filesystem::file_size(records_path());
  ASSERT_GT(complete_size, rune::storage::kRecordsFileHeaderBytes);
  std::filesystem::resize_file(records_path(), complete_size - 1U);

  auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  ASSERT_EQ(reopened.value()->take_loaded_collections().at(0).mutations.size(), 0U);
  EXPECT_EQ(std::filesystem::file_size(records_path()),
            rune::storage::kRecordsFileHeaderBytes);
}

TEST_F(StorageEngineTest, RejectsMalformedManifest) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());

  {
    std::ofstream manifest(manifest_path(), std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(manifest);
    manifest << "{not-json";
    ASSERT_TRUE(manifest);
  }

  const auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_FALSE(reopened);
  EXPECT_EQ(reopened.error().code, rune::ErrorCode::kCorruptionDetected);
}

TEST_F(StorageEngineTest, DeletesCollectionStorageDurably) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->delete_collection("documents"));
  EXPECT_FALSE(std::filesystem::exists(data_directory_ / "documents"));
  ASSERT_TRUE(opened.value()->close());

  auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  EXPECT_TRUE(reopened.value()->take_loaded_collections().empty());
}

TEST_F(StorageEngineTest, ReportsAnAbsentCleanShutdownMarker) {
  auto opened = rune::storage::StorageEngine::open(data_directory_);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->create_collection(config()));
  ASSERT_TRUE(opened.value()->close());
  ASSERT_TRUE(std::filesystem::remove(data_directory_ / ".clean-shutdown"));

  auto reopened = rune::storage::StorageEngine::open(data_directory_);

  ASSERT_TRUE(reopened);
  EXPECT_FALSE(reopened.value()->previous_shutdown_was_clean());
}

}  // namespace
