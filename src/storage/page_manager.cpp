#include "wick/storage/page_manager.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>

#include <sys/stat.h>
#include <sys/types.h>

#include "wick/error.hpp"
#include "wick/result.hpp"
#include "wick/storage/page.hpp"

namespace wick::storage {
namespace {

Error storage_error(std::string message) {
  return {ErrorCode::kStorageError, std::move(message)};
}

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

std::string errno_message(std::string_view operation) {
  return std::string(operation) + ": " + std::strerror(errno);
}

Result<std::uint64_t> page_offset(PageId page_id) {
  if (page_id >
      std::numeric_limits<std::uint64_t>::max() / kPageSize) {
    return Result<std::uint64_t>::failure(
        storage_error("page offset exceeds the storage limit"));
  }
  const std::uint64_t offset = page_id * kPageSize;
  if (offset >
      static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
    return Result<std::uint64_t>::failure(
        storage_error("page offset exceeds the platform limit"));
  }
  return Result<std::uint64_t>::success(offset);
}

Result<std::size_t> read_at_most(int descriptor,
                                 std::span<std::byte> bytes,
                                 std::uint64_t offset) {
  std::size_t read_bytes = 0;
  while (read_bytes < bytes.size()) {
    const auto current_offset =
        static_cast<off_t>(offset + read_bytes);
    const auto result =
        ::pread(descriptor, bytes.data() + read_bytes,
                bytes.size() - read_bytes, current_offset);
    if (result < 0 && errno == EINTR) {
      continue;
    }
    if (result < 0) {
      return Result<std::size_t>::failure(
          storage_error(errno_message("page read failed")));
    }
    if (result == 0) {
      break;
    }
    read_bytes += static_cast<std::size_t>(result);
  }
  return Result<std::size_t>::success(read_bytes);
}

Status write_all_at(int descriptor, std::span<const std::byte> bytes,
                    std::uint64_t offset) {
  std::size_t written = 0;
  while (written < bytes.size()) {
    const auto current_offset =
        static_cast<off_t>(offset + written);
    const auto result =
        ::pwrite(descriptor, bytes.data() + written,
                 bytes.size() - written, current_offset);
    if (result < 0 && errno == EINTR) {
      continue;
    }
    if (result < 0) {
      return Status::failure(
          storage_error(errno_message("page write failed")));
    }
    if (result == 0) {
      return Status::failure(
          storage_error("page write made no progress"));
    }
    written += static_cast<std::size_t>(result);
  }
  return Status::success();
}

Status sync_descriptor(int descriptor) {
  int result = -1;
  do {
    result = ::fsync(descriptor);
  } while (result < 0 && errno == EINTR);
  if (result < 0) {
    return Status::failure(
        storage_error(errno_message("page file sync failed")));
  }
  return Status::success();
}

}  // namespace

Result<std::unique_ptr<PageManager>> PageManager::open(
    std::filesystem::path path, PageFileMode mode) {
  int flags = O_RDWR | O_CLOEXEC;
  if (mode == PageFileMode::kCreateNew) {
    flags |= O_CREAT | O_EXCL;
  } else if (mode == PageFileMode::kOpenOrCreate) {
    flags |= O_CREAT;
  }

  int descriptor = -1;
  do {
    descriptor = ::open(path.c_str(), flags, 0644);
  } while (descriptor < 0 && errno == EINTR);
  if (descriptor < 0) {
    return Result<std::unique_ptr<PageManager>>::failure(
        storage_error(errno_message("page file open failed")));
  }

  struct stat metadata {};
  if (::fstat(descriptor, &metadata) != 0) {
    const auto error = storage_error(
        errno_message("page file metadata read failed"));
    static_cast<void>(::close(descriptor));
    return Result<std::unique_ptr<PageManager>>::failure(error);
  }
  if (!S_ISREG(metadata.st_mode)) {
    static_cast<void>(::close(descriptor));
    return Result<std::unique_ptr<PageManager>>::failure(
        storage_error("page path is not a regular file"));
  }
  if (metadata.st_size < 0 ||
      static_cast<std::uint64_t>(metadata.st_size) % kPageSize != 0) {
    static_cast<void>(::close(descriptor));
    return Result<std::unique_ptr<PageManager>>::failure(
        corruption("page file contains a partial physical page"));
  }
  const auto physical_pages =
      static_cast<std::uint64_t>(metadata.st_size) / kPageSize;
  if (physical_pages > std::numeric_limits<std::size_t>::max()) {
    static_cast<void>(::close(descriptor));
    return Result<std::unique_ptr<PageManager>>::failure(
        storage_error("page count exceeds the platform limit"));
  }

  return Result<std::unique_ptr<PageManager>>::success(
      std::unique_ptr<PageManager>(new PageManager(
          std::move(path), descriptor,
          static_cast<std::size_t>(physical_pages))));
}

PageManager::PageManager(std::filesystem::path path, int descriptor,
                         std::size_t page_count)
    : path_(std::move(path)),
      descriptor_(descriptor),
      page_count_(page_count) {}

PageManager::~PageManager() {
  if (descriptor_ >= 0) {
    static_cast<void>(::close(descriptor_));
  }
}

Result<Page> PageManager::read_page(PageId page_id) {
  std::scoped_lock lock(mutex_);
  if (page_id >= page_count_) {
    return Result<Page>::failure(
        {ErrorCode::kInvalidArgument, "page ID is out of range"});
  }
  auto offset = page_offset(page_id);
  if (!offset) {
    return Result<Page>::failure(offset.error());
  }
  std::array<std::byte, kPageSize> bytes{};
  auto read = read_at_most(descriptor_, bytes, offset.value());
  if (!read) {
    return Result<Page>::failure(read.error());
  }
  if (read.value() != bytes.size()) {
    return Result<Page>::failure(
        corruption("page file ended inside a physical page"));
  }
  return decode_page(bytes, page_id);
}

Status PageManager::write_page(const Page& page) {
  std::scoped_lock lock(mutex_);
  if (page.id() >= page_count_) {
    return Status::failure(
        {ErrorCode::kInvalidArgument, "page ID is out of range"});
  }
  auto offset = page_offset(page.id());
  if (!offset) {
    return Status::failure(offset.error());
  }
  const auto bytes = encode_page(page);
  return write_all_at(descriptor_, bytes, offset.value());
}

Result<Page> PageManager::allocate_page() {
  std::scoped_lock lock(mutex_);
  if (page_count_ ==
      static_cast<std::size_t>(
          std::numeric_limits<PageId>::max())) {
    return Result<Page>::failure(
        storage_error("page IDs are exhausted"));
  }
  const PageId page_id = static_cast<PageId>(page_count_);
  auto offset = page_offset(page_id);
  if (!offset) {
    return Result<Page>::failure(offset.error());
  }
  Page page(page_id);
  const auto bytes = encode_page(page);
  const auto write_status =
      write_all_at(descriptor_, bytes, offset.value());
  if (!write_status) {
    return Result<Page>::failure(write_status.error());
  }
  ++page_count_;
  return Result<Page>::success(std::move(page));
}

Status PageManager::truncate_pages(std::size_t page_count) {
  std::scoped_lock lock(mutex_);
  if (page_count > page_count_) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "cannot grow a page file by truncating it"});
  }
  if (page_count >
      static_cast<std::size_t>(
          std::numeric_limits<off_t>::max()) / kPageSize) {
    return Status::failure(
        storage_error("page file size exceeds the platform limit"));
  }
  int result = -1;
  do {
    result = ::ftruncate(
        descriptor_, static_cast<off_t>(page_count * kPageSize));
  } while (result < 0 && errno == EINTR);
  if (result < 0) {
    return Status::failure(
        storage_error(errno_message("page file truncate failed")));
  }
  page_count_ = page_count;
  return sync_descriptor(descriptor_);
}

Status PageManager::flush() {
  std::scoped_lock lock(mutex_);
  return sync_descriptor(descriptor_);
}

std::size_t PageManager::page_count() const {
  std::scoped_lock lock(mutex_);
  return page_count_;
}

}  // namespace wick::storage
