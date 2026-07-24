#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace rune {

[[nodiscard]] std::uint32_t crc32(std::span<const std::byte> bytes) noexcept;

}  // namespace rune
