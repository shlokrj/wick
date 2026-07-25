#include "rune/storage/page.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>

#include "rune/common/checksum.hpp"
#include "rune/error.hpp"
#include "rune/result.hpp"

namespace rune::storage {
namespace {

constexpr std::array<std::byte, 8> kPageMagic{
    std::byte{'R'}, std::byte{'U'}, std::byte{'N'}, std::byte{'E'},
    std::byte{'P'}, std::byte{'A'}, std::byte{'G'}, std::byte{'E'},
};

void write_u16(std::span<std::byte> output, std::size_t offset,
               std::uint16_t value) {
  output[offset] = static_cast<std::byte>(value & 0xFFU);
  output[offset + 1U] =
      static_cast<std::byte>((value >> 8U) & 0xFFU);
}

void write_u32(std::span<std::byte> output, std::size_t offset,
               std::uint32_t value) {
  for (unsigned int byte = 0; byte < 4U; ++byte) {
    output[offset + byte] =
        static_cast<std::byte>((value >> (byte * 8U)) & 0xFFU);
  }
}

void write_u64(std::span<std::byte> output, std::size_t offset,
               std::uint64_t value) {
  for (unsigned int byte = 0; byte < 8U; ++byte) {
    output[offset + byte] =
        static_cast<std::byte>((value >> (byte * 8U)) & 0xFFU);
  }
}

std::uint16_t read_u16(std::span<const std::byte> input,
                       std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<std::uint16_t>(input[offset]) |
      static_cast<std::uint16_t>(
          std::to_integer<std::uint16_t>(input[offset + 1U]) << 8U));
}

std::uint32_t read_u32(std::span<const std::byte> input,
                       std::size_t offset) {
  std::uint32_t value = 0;
  for (unsigned int byte = 0; byte < 4U; ++byte) {
    value |= std::to_integer<std::uint32_t>(input[offset + byte])
             << (byte * 8U);
  }
  return value;
}

std::uint64_t read_u64(std::span<const std::byte> input,
                       std::size_t offset) {
  std::uint64_t value = 0;
  for (unsigned int byte = 0; byte < 8U; ++byte) {
    value |= std::to_integer<std::uint64_t>(input[offset + byte])
             << (byte * 8U);
  }
  return value;
}

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

}  // namespace

Status Page::resize(std::size_t payload_size) {
  if (payload_size > kPagePayloadBytes) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "page payload exceeds the configured page capacity"});
  }
  if (payload_size < payload_size_) {
    std::fill(payload_.begin() + static_cast<std::ptrdiff_t>(payload_size),
              payload_.begin() + static_cast<std::ptrdiff_t>(payload_size_),
              std::byte{0});
  }
  payload_size_ = payload_size;
  return Status::success();
}

std::array<std::byte, kPageSize> encode_page(const Page& page) {
  static_assert(kPagePayloadBytes <=
                std::numeric_limits<std::uint32_t>::max());

  std::array<std::byte, kPageSize> bytes{};
  std::ranges::copy(kPageMagic, bytes.begin());
  write_u16(bytes, 8, kPageFormatVersion);
  write_u16(bytes, 10, static_cast<std::uint16_t>(kPageHeaderBytes));
  write_u32(bytes, 12, 0);
  write_u64(bytes, 16, page.id_);
  write_u32(bytes, 24,
            static_cast<std::uint32_t>(page.payload_size_));
  write_u32(bytes, 28, crc32(page.payload()));
  std::ranges::copy(page.payload(), bytes.begin() + kPageHeaderBytes);
  return bytes;
}

Result<Page> decode_page(std::span<const std::byte> bytes,
                         PageId expected_page_id) {
  if (bytes.size() != kPageSize) {
    return Result<Page>::failure(
        corruption("physical page size is invalid"));
  }
  if (!std::ranges::equal(bytes.first(kPageMagic.size()), kPageMagic)) {
    return Result<Page>::failure(corruption("page magic is invalid"));
  }
  if (read_u16(bytes, 8) != kPageFormatVersion) {
    return Result<Page>::failure(corruption("page version is unsupported"));
  }
  if (read_u16(bytes, 10) != kPageHeaderBytes) {
    return Result<Page>::failure(corruption("page header size is invalid"));
  }
  if (read_u32(bytes, 12) != 0) {
    return Result<Page>::failure(
        corruption("page reserved field is not zero"));
  }
  const PageId page_id = read_u64(bytes, 16);
  if (page_id != expected_page_id) {
    return Result<Page>::failure(
        corruption("page ID does not match its physical offset"));
  }
  const auto payload_size = read_u32(bytes, 24);
  if (payload_size > kPagePayloadBytes) {
    return Result<Page>::failure(
        corruption("page payload length exceeds page capacity"));
  }
  const auto payload =
      bytes.subspan(kPageHeaderBytes, payload_size);
  if (crc32(payload) != read_u32(bytes, 28)) {
    return Result<Page>::failure(
        corruption("page payload checksum does not match"));
  }
  if (!std::ranges::all_of(
          bytes.subspan(kPageHeaderBytes + payload_size),
          [](std::byte value) { return value == std::byte{0}; })) {
    return Result<Page>::failure(
        corruption("unused page payload bytes are not zero"));
  }

  Page page(page_id);
  std::ranges::copy(payload, page.payload_.begin());
  page.payload_size_ = payload_size;
  return Result<Page>::success(std::move(page));
}

}  // namespace rune::storage
