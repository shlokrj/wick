#include "wick/storage/buffer_pool.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <utility>

#include "wick/error.hpp"
#include "wick/result.hpp"
#include "wick/storage/page.hpp"
#include "wick/storage/page_manager.hpp"

namespace wick::storage {

PinnedPage::PinnedPage(PinnedPage&& other) noexcept
    : pool_(std::exchange(other.pool_, nullptr)),
      frame_index_(other.frame_index_),
      generation_(other.generation_) {}

PinnedPage& PinnedPage::operator=(PinnedPage&& other) noexcept {
  if (this != &other) {
    release();
    pool_ = std::exchange(other.pool_, nullptr);
    frame_index_ = other.frame_index_;
    generation_ = other.generation_;
  }
  return *this;
}

PinnedPage::~PinnedPage() { release(); }

PageId PinnedPage::id() const {
  if (pool_ == nullptr) {
    throw std::logic_error("pinned page has been released");
  }
  std::scoped_lock lock(pool_->mutex_);
  return pool_->pinned_frame(frame_index_, generation_).page->id();
}

std::size_t PinnedPage::payload_size() const {
  if (pool_ == nullptr) {
    throw std::logic_error("pinned page has been released");
  }
  std::scoped_lock lock(pool_->mutex_);
  return pool_->pinned_frame(frame_index_, generation_)
      .page->payload_size();
}

std::span<const std::byte> PinnedPage::payload() const {
  if (pool_ == nullptr) {
    throw std::logic_error("pinned page has been released");
  }
  std::scoped_lock lock(pool_->mutex_);
  return pool_->pinned_frame(frame_index_, generation_).page->payload();
}

std::span<std::byte> PinnedPage::mutable_payload() {
  if (pool_ == nullptr) {
    throw std::logic_error("pinned page has been released");
  }
  std::scoped_lock lock(pool_->mutex_);
  auto& frame = pool_->pinned_frame(frame_index_, generation_);
  frame.dirty = true;
  return frame.page->mutable_payload();
}

Status PinnedPage::resize(std::size_t payload_size) {
  if (pool_ == nullptr) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "pinned page has been released"});
  }
  return pool_->resize_page(frame_index_, generation_, payload_size);
}

void PinnedPage::release() noexcept {
  if (pool_ != nullptr) {
    pool_->unpin(frame_index_, generation_);
    pool_ = nullptr;
  }
}

Result<std::unique_ptr<BufferPool>> BufferPool::open(
    std::filesystem::path path, std::size_t capacity,
    PageFileMode mode) {
  if (capacity == 0) {
    return Result<std::unique_ptr<BufferPool>>::failure(
        {ErrorCode::kInvalidArgument,
         "buffer pool capacity must be greater than zero"});
  }
  auto manager = PageManager::open(std::move(path), mode);
  if (!manager) {
    return Result<std::unique_ptr<BufferPool>>::failure(manager.error());
  }
  return Result<std::unique_ptr<BufferPool>>::success(
      std::unique_ptr<BufferPool>(
          new BufferPool(std::move(manager).value(), capacity)));
}

BufferPool::BufferPool(std::unique_ptr<PageManager> manager,
                       std::size_t capacity)
    : manager_(std::move(manager)), frames_(capacity) {}

BufferPool::~BufferPool() { static_cast<void>(flush_all()); }

Result<std::size_t> BufferPool::choose_frame_locked() {
  for (std::size_t index = 0; index < frames_.size(); ++index) {
    if (!frames_[index].page.has_value()) {
      return Result<std::size_t>::success(index);
    }
  }

  const std::size_t maximum_scans = frames_.size() * 2U;
  for (std::size_t scanned = 0; scanned < maximum_scans; ++scanned) {
    const std::size_t index = clock_hand_;
    clock_hand_ = (clock_hand_ + 1U) % frames_.size();
    Frame& frame = frames_[index];
    if (frame.pin_count != 0) {
      continue;
    }
    if (frame.referenced) {
      frame.referenced = false;
      continue;
    }
    return Result<std::size_t>::success(index);
  }
  return Result<std::size_t>::failure(
      {ErrorCode::kStorageError,
       "buffer pool has no evictable frame because every page is pinned"});
}

Status BufferPool::flush_frame_locked(std::size_t frame_index) {
  Frame& frame = frames_[frame_index];
  if (!frame.page.has_value() || !frame.dirty) {
    return Status::success();
  }
  const auto write_status = manager_->write_page(*frame.page);
  if (!write_status) {
    return write_status;
  }
  frame.dirty = false;
  ++metrics_.dirty_flushes;
  return Status::success();
}

void BufferPool::install_page_locked(std::size_t frame_index,
                                     Page page) {
  Frame& frame = frames_[frame_index];
  if (frame.page.has_value()) {
    page_table_.erase(frame.page->id());
    ++metrics_.evictions;
  }
  frame.page = std::move(page);
  frame.pin_count = 1;
  frame.dirty = false;
  frame.referenced = true;
  ++frame.generation;
  page_table_.emplace(frame.page->id(), frame_index);
}

Result<PinnedPage> BufferPool::fetch_page(PageId page_id) {
  std::scoped_lock lock(mutex_);
  const auto existing = page_table_.find(page_id);
  if (existing != page_table_.end()) {
    Frame& frame = frames_[existing->second];
    ++frame.pin_count;
    frame.referenced = true;
    ++metrics_.hits;
    return Result<PinnedPage>::success(
        PinnedPage(this, existing->second, frame.generation));
  }

  ++metrics_.misses;
  auto selected = choose_frame_locked();
  if (!selected) {
    return Result<PinnedPage>::failure(selected.error());
  }
  const auto flush_status = flush_frame_locked(selected.value());
  if (!flush_status) {
    return Result<PinnedPage>::failure(flush_status.error());
  }
  auto loaded = manager_->read_page(page_id);
  if (!loaded) {
    return Result<PinnedPage>::failure(loaded.error());
  }
  install_page_locked(selected.value(), std::move(loaded).value());
  return Result<PinnedPage>::success(
      PinnedPage(this, selected.value(),
                 frames_[selected.value()].generation));
}

Result<PinnedPage> BufferPool::new_page() {
  std::scoped_lock lock(mutex_);
  auto selected = choose_frame_locked();
  if (!selected) {
    return Result<PinnedPage>::failure(selected.error());
  }
  const auto flush_status = flush_frame_locked(selected.value());
  if (!flush_status) {
    return Result<PinnedPage>::failure(flush_status.error());
  }
  auto allocated = manager_->allocate_page();
  if (!allocated) {
    return Result<PinnedPage>::failure(allocated.error());
  }
  install_page_locked(selected.value(),
                      std::move(allocated).value());
  return Result<PinnedPage>::success(
      PinnedPage(this, selected.value(),
                 frames_[selected.value()].generation));
}

Status BufferPool::flush_page(PageId page_id) {
  std::scoped_lock lock(mutex_);
  const auto found = page_table_.find(page_id);
  if (found == page_table_.end()) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "page is not resident in the buffer pool"});
  }
  const auto flush_status = flush_frame_locked(found->second);
  if (!flush_status) {
    return flush_status;
  }
  return manager_->flush();
}

Status BufferPool::flush_all() {
  std::scoped_lock lock(mutex_);
  for (std::size_t index = 0; index < frames_.size(); ++index) {
    const auto flush_status = flush_frame_locked(index);
    if (!flush_status) {
      return flush_status;
    }
  }
  return manager_->flush();
}

Status BufferPool::truncate_pages(std::size_t page_count) {
  std::scoped_lock lock(mutex_);
  if (page_count > manager_->page_count()) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "cannot grow a buffer pool file by truncating it"});
  }
  for (const auto& [page_id, frame_index] : page_table_) {
    if (page_id >= page_count && frames_[frame_index].pin_count != 0) {
      return Status::failure(
          {ErrorCode::kStorageError,
           "cannot truncate a page that is currently pinned"});
    }
  }
  for (auto iterator = page_table_.begin();
       iterator != page_table_.end();) {
    if (iterator->first < page_count) {
      ++iterator;
      continue;
    }
    Frame& frame = frames_[iterator->second];
    frame.page.reset();
    frame.pin_count = 0;
    frame.dirty = false;
    frame.referenced = false;
    ++frame.generation;
    iterator = page_table_.erase(iterator);
  }
  return manager_->truncate_pages(page_count);
}

BufferPoolMetrics BufferPool::metrics() const {
  std::scoped_lock lock(mutex_);
  return metrics_;
}

void BufferPool::reset_metrics() {
  std::scoped_lock lock(mutex_);
  metrics_ = {};
}

std::size_t BufferPool::resident_pages() const {
  std::scoped_lock lock(mutex_);
  return page_table_.size();
}

std::size_t BufferPool::page_count() const {
  return manager_->page_count();
}

void BufferPool::unpin(std::size_t frame_index,
                       std::uint64_t generation) noexcept {
  std::scoped_lock lock(mutex_);
  Frame& frame = frames_[frame_index];
  if (frame.generation != generation || frame.pin_count == 0) {
    assert(false && "pinned page handle is stale");
    return;
  }
  --frame.pin_count;
}

BufferPool::Frame& BufferPool::pinned_frame(
    std::size_t frame_index, std::uint64_t generation) {
  Frame& frame = frames_.at(frame_index);
  if (frame.generation != generation || frame.pin_count == 0 ||
      !frame.page.has_value()) {
    throw std::logic_error("pinned page handle is stale");
  }
  return frame;
}

const BufferPool::Frame& BufferPool::pinned_frame(
    std::size_t frame_index, std::uint64_t generation) const {
  const Frame& frame = frames_.at(frame_index);
  if (frame.generation != generation || frame.pin_count == 0 ||
      !frame.page.has_value()) {
    throw std::logic_error("pinned page handle is stale");
  }
  return frame;
}

void BufferPool::mark_dirty(std::size_t frame_index,
                            std::uint64_t generation) {
  std::scoped_lock lock(mutex_);
  pinned_frame(frame_index, generation).dirty = true;
}

Status BufferPool::resize_page(std::size_t frame_index,
                               std::uint64_t generation,
                               std::size_t payload_size) {
  std::scoped_lock lock(mutex_);
  Frame& frame = pinned_frame(frame_index, generation);
  const auto resize_status = frame.page->resize(payload_size);
  if (resize_status) {
    frame.dirty = true;
  }
  return resize_status;
}

}  // namespace wick::storage
