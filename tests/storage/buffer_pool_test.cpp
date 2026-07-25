#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

#include <unistd.h>

#include "rune/error.hpp"
#include "rune/storage/buffer_pool.hpp"
#include "rune/storage/page.hpp"
#include "rune/storage/page_manager.hpp"

namespace {

class BufferPoolTest : public ::testing::Test {
 protected:
  BufferPoolTest()
      : path_(std::filesystem::temp_directory_path() /
              ("rune-buffer-pool-" + std::to_string(::getpid()) + "-" +
               std::to_string(next_path_.fetch_add(1)) + ".dat")) {}

  ~BufferPoolTest() override {
    std::error_code error;
    std::filesystem::remove(path_, error);
  }

  void create_pages(std::size_t count) {
    auto manager = rune::storage::PageManager::open(
        path_, rune::storage::PageFileMode::kCreateNew);
    ASSERT_TRUE(manager);
    for (std::size_t index = 0; index < count; ++index) {
      auto page = manager.value()->allocate_page();
      ASSERT_TRUE(page);
      page.value().mutable_payload()[0] =
          static_cast<std::byte>(index + 1U);
      ASSERT_TRUE(page.value().resize(1));
      ASSERT_TRUE(manager.value()->write_page(page.value()));
    }
    ASSERT_TRUE(manager.value()->flush());
  }

  static std::atomic<std::uint64_t> next_path_;
  std::filesystem::path path_;
};

std::atomic<std::uint64_t> BufferPoolTest::next_path_{0};

TEST_F(BufferPoolTest, ReturnsHitsAndEnforcesCapacityWithClockEviction) {
  create_pages(3);
  auto pool = rune::storage::BufferPool::open(
      path_, 2, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(pool);

  ASSERT_TRUE(pool.value()->fetch_page(0));
  ASSERT_TRUE(pool.value()->fetch_page(1));
  ASSERT_EQ(pool.value()->resident_pages(), 2U);
  ASSERT_TRUE(pool.value()->fetch_page(1));
  ASSERT_TRUE(pool.value()->fetch_page(2));

  const auto metrics = pool.value()->metrics();
  EXPECT_EQ(metrics.hits, 1U);
  EXPECT_EQ(metrics.misses, 3U);
  EXPECT_EQ(metrics.evictions, 1U);
  EXPECT_DOUBLE_EQ(metrics.hit_rate(), 0.25);
  EXPECT_EQ(pool.value()->resident_pages(), 2U);
}

TEST_F(BufferPoolTest, NeverEvictsAPinnedPage) {
  create_pages(2);
  auto pool = rune::storage::BufferPool::open(
      path_, 1, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(pool);
  auto pinned = pool.value()->fetch_page(0);
  ASSERT_TRUE(pinned);

  auto blocked = pool.value()->fetch_page(1);

  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().code, rune::ErrorCode::kStorageError);
  EXPECT_EQ(pinned.value().payload()[0], std::byte{1});
  pinned.value().release();
  EXPECT_TRUE(pool.value()->fetch_page(1));
}

TEST_F(BufferPoolTest, FlushesDirtyPagesDuringEviction) {
  create_pages(2);
  auto pool = rune::storage::BufferPool::open(
      path_, 1, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(pool);
  {
    auto page = pool.value()->fetch_page(0);
    ASSERT_TRUE(page);
    page.value().mutable_payload()[0] = std::byte{0x6A};
  }
  ASSERT_TRUE(pool.value()->fetch_page(1));
  ASSERT_TRUE(pool.value()->flush_all());
  EXPECT_EQ(pool.value()->metrics().dirty_flushes, 1U);
  pool.value().reset();

  auto manager = rune::storage::PageManager::open(
      path_, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(manager);
  auto persisted = manager.value()->read_page(0);
  ASSERT_TRUE(persisted);
  EXPECT_EQ(persisted.value().payload()[0], std::byte{0x6A});
}

TEST_F(BufferPoolTest, PersistsNewDirtyPagesOnExplicitFlush) {
  auto pool = rune::storage::BufferPool::open(
      path_, 2, rune::storage::PageFileMode::kCreateNew);
  ASSERT_TRUE(pool);
  {
    auto page = pool.value()->new_page();
    ASSERT_TRUE(page);
    EXPECT_EQ(page.value().id(), 0U);
    page.value().mutable_payload()[0] = std::byte{0x31};
    ASSERT_TRUE(page.value().resize(1));
  }
  ASSERT_TRUE(pool.value()->flush_all());
  EXPECT_EQ(pool.value()->page_count(), 1U);
  EXPECT_EQ(pool.value()->metrics().dirty_flushes, 1U);
  pool.value().reset();

  auto reopened = rune::storage::BufferPool::open(
      path_, 1, rune::storage::PageFileMode::kOpenExisting);
  ASSERT_TRUE(reopened);
  auto page = reopened.value()->fetch_page(0);
  ASSERT_TRUE(page);
  EXPECT_EQ(page.value().payload()[0], std::byte{0x31});
}

TEST_F(BufferPoolTest, RejectsZeroCapacity) {
  auto pool = rune::storage::BufferPool::open(
      path_, 0, rune::storage::PageFileMode::kCreateNew);

  ASSERT_FALSE(pool);
  EXPECT_EQ(pool.error().code, rune::ErrorCode::kInvalidArgument);
}

}  // namespace
