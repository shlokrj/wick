#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "rune/result.hpp"
#include "rune/storage/page.hpp"
#include "rune/storage/page_manager.hpp"

namespace rune::storage {

struct BufferPoolMetrics {
  std::uint64_t hits{0};
  std::uint64_t misses{0};
  std::uint64_t evictions{0};
  std::uint64_t dirty_flushes{0};

  [[nodiscard]] double hit_rate() const noexcept {
    const auto accesses = hits + misses;
    return accesses == 0
               ? 0.0
               : static_cast<double>(hits) /
                     static_cast<double>(accesses);
  }

  friend bool operator==(const BufferPoolMetrics&,
                         const BufferPoolMetrics&) = default;
};

class BufferPool;

class PinnedPage {
 public:
  PinnedPage(const PinnedPage&) = delete;
  PinnedPage& operator=(const PinnedPage&) = delete;
  PinnedPage(PinnedPage&& other) noexcept;
  PinnedPage& operator=(PinnedPage&& other) noexcept;
  ~PinnedPage();

  [[nodiscard]] PageId id() const;
  [[nodiscard]] std::size_t payload_size() const;
  [[nodiscard]] std::span<const std::byte> payload() const;
  [[nodiscard]] std::span<std::byte> mutable_payload();
  [[nodiscard]] Status resize(std::size_t payload_size);
  void release() noexcept;

 private:
  friend class BufferPool;
  PinnedPage(BufferPool* pool, std::size_t frame_index,
             std::uint64_t generation)
      : pool_(pool),
        frame_index_(frame_index),
        generation_(generation) {}

  BufferPool* pool_;
  std::size_t frame_index_;
  std::uint64_t generation_;
};

class BufferPool {
 public:
  [[nodiscard]] static Result<std::unique_ptr<BufferPool>> open(
      std::filesystem::path path, std::size_t capacity,
      PageFileMode mode = PageFileMode::kOpenOrCreate);

  BufferPool(const BufferPool&) = delete;
  BufferPool& operator=(const BufferPool&) = delete;
  BufferPool(BufferPool&&) = delete;
  BufferPool& operator=(BufferPool&&) = delete;
  ~BufferPool();

  [[nodiscard]] Result<PinnedPage> fetch_page(PageId page_id);
  [[nodiscard]] Result<PinnedPage> new_page();
  [[nodiscard]] Status flush_page(PageId page_id);
  [[nodiscard]] Status flush_all();
  [[nodiscard]] Status truncate_pages(std::size_t page_count);

  [[nodiscard]] BufferPoolMetrics metrics() const;
  void reset_metrics();
  [[nodiscard]] std::size_t capacity() const noexcept {
    return frames_.size();
  }
  [[nodiscard]] std::size_t resident_pages() const;
  [[nodiscard]] std::size_t page_count() const;

 private:
  friend class PinnedPage;

  struct Frame {
    std::optional<Page> page;
    std::size_t pin_count{0};
    bool dirty{false};
    bool referenced{false};
    std::uint64_t generation{0};
  };

  BufferPool(std::unique_ptr<PageManager> manager,
             std::size_t capacity);

  [[nodiscard]] Result<std::size_t> choose_frame_locked();
  [[nodiscard]] Status flush_frame_locked(std::size_t frame_index);
  void install_page_locked(std::size_t frame_index, Page page);
  void unpin(std::size_t frame_index,
             std::uint64_t generation) noexcept;
  [[nodiscard]] Frame& pinned_frame(std::size_t frame_index,
                                    std::uint64_t generation);
  [[nodiscard]] const Frame& pinned_frame(
      std::size_t frame_index, std::uint64_t generation) const;
  void mark_dirty(std::size_t frame_index, std::uint64_t generation);
  [[nodiscard]] Status resize_page(std::size_t frame_index,
                                   std::uint64_t generation,
                                   std::size_t payload_size);

  std::unique_ptr<PageManager> manager_;
  std::vector<Frame> frames_;
  std::unordered_map<PageId, std::size_t> page_table_;
  std::size_t clock_hand_{0};
  BufferPoolMetrics metrics_;
  mutable std::mutex mutex_;
};

}  // namespace rune::storage
