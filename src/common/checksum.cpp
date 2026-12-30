#include "wick/common/checksum.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace wick {
namespace {

constexpr std::array<std::uint32_t, 256> make_crc32_table() {
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t index = 0; index < table.size(); ++index) {
    std::uint32_t value = index;
    for (int bit = 0; bit < 8; ++bit) {
      value = (value >> 1U) ^ ((value & 1U) != 0U ? 0xEDB88320U : 0U);
    }
    table[index] = value;
  }
  return table;
}

constexpr auto kCrc32Table = make_crc32_table();

}  // namespace

std::uint32_t crc32(std::span<const std::byte> bytes) noexcept {
  std::uint32_t checksum = 0xFFFFFFFFU;
  for (const std::byte byte : bytes) {
    const auto table_index =
        static_cast<std::uint8_t>(checksum ^ static_cast<std::uint8_t>(byte));
    checksum = (checksum >> 8U) ^ kCrc32Table[table_index];
  }
  return checksum ^ 0xFFFFFFFFU;
}

}  // namespace wick
