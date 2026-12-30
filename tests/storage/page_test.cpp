#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "wick/error.hpp"
#include "wick/storage/page.hpp"

namespace {

TEST(PageTest, EncodesAndDecodesExplicitHeaderAndPayload) {
  wick::storage::Page page(42);
  auto payload = page.mutable_payload();
  payload[0] = std::byte{0x11};
  payload[1] = std::byte{0x22};
  payload[2] = std::byte{0x33};
  ASSERT_TRUE(page.resize(3));

  const auto encoded = wick::storage::encode_page(page);
  auto decoded = wick::storage::decode_page(encoded, 42);

  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded.value().id(), 42U);
  EXPECT_EQ(decoded.value().payload_size(), 3U);
  EXPECT_EQ(decoded.value().payload()[0], std::byte{0x11});
  EXPECT_EQ(decoded.value().payload()[1], std::byte{0x22});
  EXPECT_EQ(decoded.value().payload()[2], std::byte{0x33});
}

TEST(PageTest, RejectsWrongPageIdAndChecksumDamage) {
  wick::storage::Page page(7);
  page.mutable_payload()[0] = std::byte{0x5A};
  ASSERT_TRUE(page.resize(1));
  auto encoded = wick::storage::encode_page(page);

  auto wrong_id = wick::storage::decode_page(encoded, 8);
  ASSERT_FALSE(wrong_id);
  EXPECT_EQ(wrong_id.error().code,
            wick::ErrorCode::kCorruptionDetected);

  encoded[wick::storage::kPageHeaderBytes] ^= std::byte{0x01};
  auto damaged = wick::storage::decode_page(encoded, 7);
  ASSERT_FALSE(damaged);
  EXPECT_EQ(damaged.error().code,
            wick::ErrorCode::kCorruptionDetected);
}

TEST(PageTest, ClearsBytesWhenPayloadShrinks) {
  wick::storage::Page page(0);
  std::ranges::fill(page.mutable_payload(), std::byte{0x7F});
  ASSERT_TRUE(page.resize(8));
  ASSERT_TRUE(page.resize(2));

  const auto encoded = wick::storage::encode_page(page);
  EXPECT_EQ(encoded[wick::storage::kPageHeaderBytes], std::byte{0x7F});
  EXPECT_EQ(encoded[wick::storage::kPageHeaderBytes + 1U],
            std::byte{0x7F});
  EXPECT_EQ(encoded[wick::storage::kPageHeaderBytes + 2U], std::byte{0});
}

TEST(PageTest, RejectsPayloadLargerThanCapacity) {
  wick::storage::Page page;
  const auto resized = page.resize(wick::storage::kPagePayloadBytes + 1U);

  ASSERT_FALSE(resized);
  EXPECT_EQ(resized.error().code, wick::ErrorCode::kInvalidArgument);
}

}  // namespace
