#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>

#include "rune/result.hpp"
#include "rune/storage/page.hpp"

namespace rune::storage {

enum class PageFileMode {
  kOpenExisting,
  kCreateNew,
  kOpenOrCreate,
};

class PageManager {
 public:
  [[nodiscard]] static Result<std::unique_ptr<PageManager>> open(
      std::filesystem::path path,
      PageFileMode mode = PageFileMode::kOpenOrCreate);

  PageManager(const PageManager&) = delete;
  PageManager& operator=(const PageManager&) = delete;
  PageManager(PageManager&&) = delete;
  PageManager& operator=(PageManager&&) = delete;
  ~PageManager();

  [[nodiscard]] Result<Page> read_page(PageId page_id);
  [[nodiscard]] Status write_page(const Page& page);
  [[nodiscard]] Result<Page> allocate_page();
  [[nodiscard]] Status truncate_pages(std::size_t page_count);
  [[nodiscard]] Status flush();

  [[nodiscard]] std::size_t page_count() const;
  [[nodiscard]] const std::filesystem::path& path() const noexcept {
    return path_;
  }

 private:
  PageManager(std::filesystem::path path, int descriptor,
              std::size_t page_count);

  std::filesystem::path path_;
  int descriptor_;
  std::size_t page_count_;
  mutable std::mutex mutex_;
};

}  // namespace rune::storage
