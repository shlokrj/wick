#include "rune/storage/paged_file.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <span>
#include <string>

#include "rune/error.hpp"
#include "rune/result.hpp"
#include "rune/storage/buffer_pool.hpp"
#include "rune/storage/page.hpp"
#include "rune/storage/page_manager.hpp"

namespace rune::storage {
namespace {

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

}  // namespace

Result<std::unique_ptr<PagedFile>> PagedFile::open(
    std::filesystem::path path, std::size_t buffer_pool_capacity,
    PageFileMode mode) {
  auto pool = BufferPool::open(
      std::move(path), buffer_pool_capacity, mode);
  if (!pool) {
    return Result<std::unique_ptr<PagedFile>>::failure(pool.error());
  }

  std::uint64_t logical_size = 0;
  const std::size_t pages = pool.value()->page_count();
  for (std::size_t index = 0; index < pages; ++index) {
    auto page = pool.value()->fetch_page(static_cast<PageId>(index));
    if (!page) {
      return Result<std::unique_ptr<PagedFile>>::failure(page.error());
    }
    if (index + 1U < pages &&
        page.value().payload_size() != kPagePayloadBytes) {
      return Result<std::unique_ptr<PagedFile>>::failure(
          corruption("non-final page is not fully occupied"));
    }
    if (logical_size >
        std::numeric_limits<std::uint64_t>::max() -
            page.value().payload_size()) {
      return Result<std::unique_ptr<PagedFile>>::failure(
          corruption("paged file logical size overflows"));
    }
    logical_size += page.value().payload_size();
  }
  pool.value()->reset_metrics();
  return Result<std::unique_ptr<PagedFile>>::success(
      std::unique_ptr<PagedFile>(
          new PagedFile(std::move(pool).value(), logical_size)));
}

Status PagedFile::append(std::span<const std::byte> bytes) {
  if (bytes.size() >
      std::numeric_limits<std::uint64_t>::max() - logical_size_) {
    return Status::failure(
        {ErrorCode::kStorageError,
         "paged file logical size exceeds the storage limit"});
  }
  while (!bytes.empty()) {
    Result<PinnedPage> page =
        logical_size_ == 0 ||
                logical_size_ % kPagePayloadBytes == 0
            ? buffer_pool_->new_page()
            : buffer_pool_->fetch_page(
                  static_cast<PageId>(buffer_pool_->page_count() - 1U));
    if (!page) {
      return Status::failure(page.error());
    }
    const std::size_t used = page.value().payload_size();
    const std::size_t copied =
        std::min(bytes.size(), kPagePayloadBytes - used);
    std::memcpy(page.value().mutable_payload().data() + used,
                bytes.data(), copied);
    const auto resize_status = page.value().resize(used + copied);
    if (!resize_status) {
      return resize_status;
    }
    bytes = bytes.subspan(copied);
    logical_size_ += copied;
  }
  return Status::success();
}

Result<std::size_t> PagedFile::read_at_most(
    std::span<std::byte> bytes, std::uint64_t offset) {
  if (offset >= logical_size_ || bytes.empty()) {
    return Result<std::size_t>::success(0);
  }
  const std::uint64_t available = logical_size_ - offset;
  const std::size_t requested = static_cast<std::size_t>(
      std::min<std::uint64_t>(available, bytes.size()));
  std::size_t read = 0;
  while (read < requested) {
    const std::uint64_t current = offset + read;
    const PageId page_id = current / kPagePayloadBytes;
    const std::size_t page_offset =
        static_cast<std::size_t>(current % kPagePayloadBytes);
    auto page = buffer_pool_->fetch_page(page_id);
    if (!page) {
      return Result<std::size_t>::failure(page.error());
    }
    if (page_offset >= page.value().payload_size()) {
      return Result<std::size_t>::failure(
          corruption("paged file contains a logical gap"));
    }
    const std::size_t copied = std::min(
        requested - read,
        page.value().payload_size() - page_offset);
    std::memcpy(bytes.data() + read,
                page.value().payload().data() + page_offset, copied);
    read += copied;
  }
  return Result<std::size_t>::success(read);
}

Status PagedFile::truncate(std::uint64_t logical_size) {
  if (logical_size > logical_size_) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "cannot grow a paged file by truncating it"});
  }
  if (logical_size == logical_size_) {
    return Status::success();
  }

  const std::size_t retained_pages =
      logical_size == 0
          ? 0
          : static_cast<std::size_t>(
                (logical_size - 1U) / kPagePayloadBytes + 1U);
  if (retained_pages != 0) {
    auto final_page = buffer_pool_->fetch_page(
        static_cast<PageId>(retained_pages - 1U));
    if (!final_page) {
      return Status::failure(final_page.error());
    }
    std::size_t final_size =
        static_cast<std::size_t>(logical_size % kPagePayloadBytes);
    if (final_size == 0) {
      final_size = kPagePayloadBytes;
    }
    const auto resize_status = final_page.value().resize(final_size);
    if (!resize_status) {
      return resize_status;
    }
    const auto flush_status =
        buffer_pool_->flush_page(final_page.value().id());
    if (!flush_status) {
      return flush_status;
    }
    final_page.value().release();
  }
  const auto truncate_status =
      buffer_pool_->truncate_pages(retained_pages);
  if (!truncate_status) {
    return truncate_status;
  }
  logical_size_ = logical_size;
  return Status::success();
}

Status PagedFile::flush() { return buffer_pool_->flush_all(); }

}  // namespace rune::storage
