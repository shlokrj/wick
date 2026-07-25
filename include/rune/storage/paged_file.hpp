#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include "rune/result.hpp"
#include "rune/storage/buffer_pool.hpp"
#include "rune/storage/page_manager.hpp"

namespace rune::storage {

inline constexpr std::size_t kDefaultBufferPoolCapacity = 64;

class PagedFile {
 public:
  [[nodiscard]] static Result<std::unique_ptr<PagedFile>> open(
      std::filesystem::path path,
      std::size_t buffer_pool_capacity = kDefaultBufferPoolCapacity,
      PageFileMode mode = PageFileMode::kOpenOrCreate);

  PagedFile(const PagedFile&) = delete;
  PagedFile& operator=(const PagedFile&) = delete;
  PagedFile(PagedFile&&) = delete;
  PagedFile& operator=(PagedFile&&) = delete;
  ~PagedFile() = default;

  [[nodiscard]] Status append(std::span<const std::byte> bytes);
  [[nodiscard]] Result<std::size_t> read_at_most(
      std::span<std::byte> bytes, std::uint64_t offset);
  [[nodiscard]] Status truncate(std::uint64_t logical_size);
  [[nodiscard]] Status flush();

  [[nodiscard]] std::uint64_t size() const noexcept {
    return logical_size_;
  }
  [[nodiscard]] std::size_t page_count() const {
    return buffer_pool_->page_count();
  }
  [[nodiscard]] BufferPoolMetrics metrics() const {
    return buffer_pool_->metrics();
  }
  void reset_metrics() { buffer_pool_->reset_metrics(); }

 private:
  PagedFile(std::unique_ptr<BufferPool> buffer_pool,
            std::uint64_t logical_size)
      : buffer_pool_(std::move(buffer_pool)),
        logical_size_(logical_size) {}

  std::unique_ptr<BufferPool> buffer_pool_;
  std::uint64_t logical_size_;
};

}  // namespace rune::storage
