#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "wick/result.hpp"

namespace wick::storage {

using PageId = std::uint64_t;

// File markers keep the project's first name, so older databases still open.
inline constexpr std::array<std::byte, 8> kPageMagic{
    std::byte{'R'}, std::byte{'U'}, std::byte{'N'}, std::byte{'E'},
    std::byte{'P'}, std::byte{'A'}, std::byte{'G'}, std::byte{'E'},
};
inline constexpr std::uint16_t kPageFormatVersion = 1;
inline constexpr std::size_t kPageSize = 16U << 10U;
inline constexpr std::size_t kPageHeaderBytes = 32;
inline constexpr std::size_t kPagePayloadBytes = kPageSize - kPageHeaderBytes;

struct PageHeader {
  std::uint16_t format_version;
  PageId page_id;
  std::uint32_t payload_bytes;
  std::uint32_t payload_checksum;

  friend bool operator==(const PageHeader&, const PageHeader&) = default;
};

class Page {
 public:
  explicit Page(PageId id = 0) : id_(id) {}

  [[nodiscard]] PageId id() const noexcept { return id_; }
  [[nodiscard]] std::size_t payload_size() const noexcept {
    return payload_size_;
  }
  [[nodiscard]] std::span<const std::byte> payload() const noexcept {
    return std::span(payload_).first(payload_size_);
  }
  [[nodiscard]] std::span<std::byte> mutable_payload() noexcept {
    return payload_;
  }
  [[nodiscard]] Status resize(std::size_t payload_size);

 private:
  friend std::array<std::byte, kPageSize> encode_page(const Page&);
  friend Result<Page> decode_page(std::span<const std::byte>, PageId);

  PageId id_;
  std::size_t payload_size_{0};
  std::array<std::byte, kPagePayloadBytes> payload_{};
};

[[nodiscard]] std::array<std::byte, kPageSize> encode_page(const Page& page);
[[nodiscard]] Result<Page> decode_page(std::span<const std::byte> bytes,
                                       PageId expected_page_id);

}  // namespace wick::storage
