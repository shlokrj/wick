#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <unistd.h>

#include "rune/storage/page.hpp"
#include "rune/storage/page_manager.hpp"
#include "rune/storage/paged_file.hpp"

namespace {

class PagedFileTest : public ::testing::Test {
 protected:
  PagedFileTest()
      : path_(std::filesystem::temp_directory_path() /
              ("rune-paged-file-" + std::to_string(::getpid()) + "-" +
               std::to_string(next_path_.fetch_add(1)) + ".dat")) {}

  ~PagedFileTest() override {
    std::error_code error;
    std::filesystem::remove(path_, error);
  }

  static std::atomic<std::uint64_t> next_path_;
  std::filesystem::path path_;
};

std::atomic<std::uint64_t> PagedFileTest::next_path_{0};

TEST_F(PagedFileTest, AppendsAndReadsAcrossPhysicalPages) {
  auto file = rune::storage::PagedFile::open(
      path_, 2, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(file);
  std::vector<std::byte> input(
      rune::storage::kPagePayloadBytes + 37U);
  for (std::size_t index = 0; index < input.size(); ++index) {
    input[index] = static_cast<std::byte>(index % 251U);
  }
  ASSERT_TRUE(file.value()->append(input));
  ASSERT_TRUE(file.value()->flush());
  EXPECT_EQ(file.value()->size(), input.size());
  EXPECT_EQ(file.value()->page_count(), 2U);
  file.value().reset();

  auto reopened = rune::storage::PagedFile::open(
      path_, 1, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(reopened);
  std::vector<std::byte> output(input.size());
  auto read = reopened.value()->read_at_most(output, 0);
  ASSERT_TRUE(read);
  EXPECT_EQ(read.value(), output.size());
  EXPECT_EQ(output, input);
}

TEST_F(PagedFileTest, ReadsRangesAtPageBoundaries) {
  auto file = rune::storage::PagedFile::open(
      path_, 2, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(file);
  std::vector<std::byte> input(
      rune::storage::kPagePayloadBytes + 8U, std::byte{0x2A});
  input[rune::storage::kPagePayloadBytes - 1U] = std::byte{0x10};
  input[rune::storage::kPagePayloadBytes] = std::byte{0x20};
  ASSERT_TRUE(file.value()->append(input));

  std::vector<std::byte> output(4);
  auto read = file.value()->read_at_most(
      output, rune::storage::kPagePayloadBytes - 2U);

  ASSERT_TRUE(read);
  ASSERT_EQ(read.value(), 4U);
  EXPECT_EQ(output[0], std::byte{0x2A});
  EXPECT_EQ(output[1], std::byte{0x10});
  EXPECT_EQ(output[2], std::byte{0x20});
  EXPECT_EQ(output[3], std::byte{0x2A});
}

TEST_F(PagedFileTest, TruncatesLogicalAndPhysicalPages) {
  auto file = rune::storage::PagedFile::open(
      path_, 2, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(file);
  std::vector<std::byte> input(
      rune::storage::kPagePayloadBytes * 2U + 10U,
      std::byte{0x45});
  ASSERT_TRUE(file.value()->append(input));
  ASSERT_TRUE(file.value()->truncate(
      rune::storage::kPagePayloadBytes + 3U));
  EXPECT_EQ(file.value()->page_count(), 2U);
  EXPECT_EQ(file.value()->size(),
            rune::storage::kPagePayloadBytes + 3U);
  file.value().reset();

  auto reopened = rune::storage::PagedFile::open(
      path_, 1, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(reopened);
  EXPECT_EQ(reopened.value()->size(),
            rune::storage::kPagePayloadBytes + 3U);
}

TEST_F(PagedFileTest, ReportsWarmCacheHits) {
  auto file = rune::storage::PagedFile::open(
      path_, 1, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(file);
  std::vector<std::byte> input(32, std::byte{0x01});
  ASSERT_TRUE(file.value()->append(input));
  ASSERT_TRUE(file.value()->flush());
  file.value()->reset_metrics();
  std::vector<std::byte> output(8);
  ASSERT_TRUE(file.value()->read_at_most(output, 0));
  ASSERT_TRUE(file.value()->read_at_most(output, 8));

  const auto metrics = file.value()->metrics();
  EXPECT_EQ(metrics.hits, 2U);
  EXPECT_EQ(metrics.misses, 0U);
  EXPECT_DOUBLE_EQ(metrics.hit_rate(), 1.0);
}

}  // namespace
