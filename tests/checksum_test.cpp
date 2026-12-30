#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "wick/common/checksum.hpp"

namespace {

TEST(ChecksumTest, MatchesStandardCrc32CheckValue) {
  constexpr std::string_view kInput = "123456789";

  const auto checksum = wick::crc32(std::as_bytes(std::span(kInput)));

  EXPECT_EQ(checksum, 0xCBF43926U);
}

TEST(ChecksumTest, DefinesEmptyPayloadChecksum) {
  constexpr std::array<std::byte, 0> kEmpty{};

  EXPECT_EQ(wick::crc32(kEmpty), 0U);
}

TEST(ChecksumTest, DetectsSingleByteChanges) {
  constexpr std::array<std::byte, 4> kFirst{
      std::byte{0x00}, std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};
  constexpr std::array<std::byte, 4> kSecond{
      std::byte{0x00}, std::byte{0x01}, std::byte{0x02}, std::byte{0x04}};

  EXPECT_NE(wick::crc32(kFirst), wick::crc32(kSecond));
}

}  // namespace
