#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <unistd.h>

#include "rune/error.hpp"
#include "rune/storage/page.hpp"
#include "rune/storage/page_manager.hpp"

namespace {

class PageManagerTest : public ::testing::Test {
 protected:
  PageManagerTest()
      : path_(std::filesystem::temp_directory_path() /
              ("rune-pages-" + std::to_string(::getpid()) + "-" +
               std::to_string(next_path_.fetch_add(1)) + ".dat")) {}

  ~PageManagerTest() override {
    std::error_code error;
    std::filesystem::remove(path_, error);
  }

  static std::atomic<std::uint64_t> next_path_;
  std::filesystem::path path_;
};

std::atomic<std::uint64_t> PageManagerTest::next_path_{0};

TEST_F(PageManagerTest, AllocatesWritesAndReloadsPages) {
  auto opened = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(opened);
  auto first = opened.value()->allocate_page();
  auto second = opened.value()->allocate_page();
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  EXPECT_EQ(first.value().id(), 0U);
  EXPECT_EQ(second.value().id(), 1U);

  second.value().mutable_payload()[0] = std::byte{0x4D};
  ASSERT_TRUE(second.value().resize(1));
  ASSERT_TRUE(opened.value()->write_page(second.value()));
  ASSERT_TRUE(opened.value()->flush());
  opened.value().reset();

  auto reopened = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(reopened);
  EXPECT_EQ(reopened.value()->page_count(), 2U);
  auto loaded = reopened.value()->read_page(1);
  ASSERT_TRUE(loaded);
  ASSERT_EQ(loaded.value().payload_size(), 1U);
  EXPECT_EQ(loaded.value().payload()[0], std::byte{0x4D});
}

TEST_F(PageManagerTest, EnforcesPageBoundsAndTruncation) {
  auto opened = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(opened);
  ASSERT_TRUE(opened.value()->allocate_page());
  ASSERT_TRUE(opened.value()->allocate_page());
  ASSERT_TRUE(opened.value()->truncate_pages(1));
  EXPECT_EQ(opened.value()->page_count(), 1U);
  EXPECT_EQ(std::filesystem::file_size(path_),
            rune::storage::kPageSize);

  const auto missing = opened.value()->read_page(1);
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().code, rune::ErrorCode::kInvalidArgument);
  EXPECT_FALSE(opened.value()->truncate_pages(2));
}

TEST_F(PageManagerTest, RejectsPartialPhysicalPage) {
  {
    std::ofstream file(path_, std::ios::binary);
    ASSERT_TRUE(file);
    file.put('x');
  }

  auto opened = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kOpenExisting);

  ASSERT_FALSE(opened);
  EXPECT_EQ(opened.error().code,
            rune::ErrorCode::kCorruptionDetected);
}

TEST_F(PageManagerTest, RejectsDuplicateCreation) {
  auto created = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(created);

  auto duplicate = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kCreateNew);

  ASSERT_FALSE(duplicate);
  EXPECT_EQ(duplicate.error().code, rune::ErrorCode::kStorageError);
}

}  // namespace
