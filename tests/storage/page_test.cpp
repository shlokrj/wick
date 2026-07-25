#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "rune/error.hpp"
#include "rune/storage/page.hpp"

namespace {

TEST(PageTest, EncodesAndDecodesExplicitHeaderAndPayload) {
  rune::storage::Page page(42);
  auto payload = page.mutable_payload();
  payload[0] = std::byte{0x11};
  payload[1] = std::byte{0x22};
  payload[2] = std::byte{0x33};
  ASSERT_TRUE(page.resize(3));

  const auto encoded = rune::storage::encode_page(page);
  auto decoded = rune::storage::decode_page(encoded, 42);

  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded.value().id(), 42U);
  EXPECT_EQ(decoded.value().payload_size(), 3U);
  EXPECT_EQ(decoded.value().payload()[0], std::byte{0x11});
  EXPECT_EQ(decoded.value().payload()[1], std::byte{0x22});
  EXPECT_EQ(decoded.value().payload()[2], std::byte{0x33});
}

TEST(PageTest, RejectsWrongPageIdAndChecksumDamage) {
  rune::storage::Page page(7);
  page.mutable_payload()[0] = std::byte{0x5A};
  ASSERT_TRUE(page.resize(1));
  auto encoded = rune::storage::encode_page(page);

  auto wrong_id = rune::storage::decode_page(encoded, 8);
  ASSERT_FALSE(wrong_id);
  EXPECT_EQ(wrong_id.error().code,
            rune::ErrorCode::kCorruptionDetected);

  encoded[rune::storage::kPageHeaderBytes] ^= std::byte{0x01};
  auto damaged = rune::storage::decode_page(encoded, 7);
  ASSERT_FALSE(damaged);
  EXPECT_EQ(damaged.error().code,
            rune::ErrorCode::kCorruptionDetected);
}

TEST(PageTest, ClearsBytesWhenPayloadShrinks) {
  rune::storage::Page page(0);
  std::ranges::fill(page.mutable_payload(), std::byte{0x7F});
  ASSERT_TRUE(page.resize(8));
  ASSERT_TRUE(page.resize(2));

  const auto encoded = rune::storage::encode_page(page);
  EXPECT_EQ(encoded[rune::storage::kPageHeaderBytes], std::byte{0x7F});
  EXPECT_EQ(encoded[rune::storage::kPageHeaderBytes + 1U],
            std::byte{0x7F});
  EXPECT_EQ(encoded[rune::storage::kPageHeaderBytes + 2U], std::byte{0});
}

TEST(PageTest, RejectsPayloadLargerThanCapacity) {
  rune::storage::Page page;
  const auto resized = page.resize(rune::storage::kPagePayloadBytes + 1U);

  ASSERT_FALSE(resized);
  EXPECT_EQ(resized.error().code, rune::ErrorCode::kInvalidArgument);
}

}  // namespace
