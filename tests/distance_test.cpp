#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <vector>

#include "wick/error.hpp"
#include "wick/vector/distance.hpp"

namespace {

using wick::ErrorCode;
using wick::vector::DistanceMetric;

TEST(DistanceTest, CosineCoversCanonicalDirections) {
  constexpr std::array<float, 2> kRight{1.0F, 0.0F};
  constexpr std::array<float, 2> kIdentical{1.0F, 0.0F};
  constexpr std::array<float, 2> kOrthogonal{0.0F, 1.0F};
  constexpr std::array<float, 2> kOpposite{-1.0F, 0.0F};

  const auto identical = wick::vector::distance(kRight, kIdentical, DistanceMetric::kCosine);
  const auto orthogonal = wick::vector::distance(kRight, kOrthogonal, DistanceMetric::kCosine);
  const auto opposite = wick::vector::distance(kRight, kOpposite, DistanceMetric::kCosine);

  ASSERT_TRUE(identical);
  ASSERT_TRUE(orthogonal);
  ASSERT_TRUE(opposite);
  EXPECT_DOUBLE_EQ(identical.value(), 0.0);
  EXPECT_DOUBLE_EQ(orthogonal.value(), 1.0);
  EXPECT_DOUBLE_EQ(opposite.value(), 2.0);
}

TEST(DistanceTest, EuclideanReturnsSquaredL2Distance) {
  constexpr std::array<float, 3> kLeft{1.0F, 2.0F, 3.0F};
  constexpr std::array<float, 3> kRight{4.0F, 6.0F, 3.0F};

  const auto result = wick::vector::distance(kLeft, kRight, DistanceMetric::kEuclidean);

  ASSERT_TRUE(result);
  EXPECT_DOUBLE_EQ(result.value(), 25.0);
}

TEST(DistanceTest, DotProductIsNegatedForLowerIsBetterRanking) {
  constexpr std::array<float, 3> kQuery{1.0F, 2.0F, -1.0F};
  constexpr std::array<float, 3> kStrongerMatch{2.0F, 2.0F, -2.0F};
  constexpr std::array<float, 3> kWeakerMatch{1.0F, 0.0F, 0.0F};

  const auto stronger =
      wick::vector::distance(kQuery, kStrongerMatch, DistanceMetric::kDotProduct);
  const auto weaker = wick::vector::distance(kQuery, kWeakerMatch, DistanceMetric::kDotProduct);

  ASSERT_TRUE(stronger);
  ASSERT_TRUE(weaker);
  EXPECT_DOUBLE_EQ(stronger.value(), -8.0);
  EXPECT_DOUBLE_EQ(weaker.value(), -1.0);
  EXPECT_LT(stronger.value(), weaker.value());
}

TEST(DistanceTest, AccumulatesLargeFiniteInputsInDoublePrecision) {
  constexpr float kLarge = std::numeric_limits<float>::max() / 4.0F;
  constexpr std::array<float, 2> kLeft{kLarge, kLarge};
  constexpr std::array<float, 2> kRight{-kLarge, -kLarge};

  const auto result = wick::vector::distance(kLeft, kRight, DistanceMetric::kEuclidean);

  ASSERT_TRUE(result);
  EXPECT_TRUE(std::isfinite(result.value()));
  EXPECT_GT(result.value(), static_cast<double>(std::numeric_limits<float>::max()));
}

TEST(DistanceTest, MatchesIndependentLongDoubleReference) {
  constexpr std::size_t kDimensions = 257;
  std::mt19937 generator(0x52554E45U);
  std::uniform_real_distribution<float> distribution(-4.0F, 4.0F);
  std::vector<float> left(kDimensions);
  std::vector<float> right(kDimensions);

  for (std::size_t index = 0; index < kDimensions; ++index) {
    left[index] = distribution(generator);
    right[index] = distribution(generator);
  }

  long double squared_l2 = 0.0L;
  long double dot = 0.0L;
  long double left_norm = 0.0L;
  long double right_norm = 0.0L;
  for (std::size_t index = 0; index < kDimensions; ++index) {
    const long double left_value = static_cast<long double>(left[index]);
    const long double right_value = static_cast<long double>(right[index]);
    const long double difference = left_value - right_value;
    squared_l2 += difference * difference;
    dot += left_value * right_value;
    left_norm += left_value * left_value;
    right_norm += right_value * right_value;
  }

  const auto euclidean = wick::vector::distance(left, right, DistanceMetric::kEuclidean);
  const auto dot_product = wick::vector::distance(left, right, DistanceMetric::kDotProduct);
  const auto cosine = wick::vector::distance(left, right, DistanceMetric::kCosine);

  ASSERT_TRUE(euclidean);
  ASSERT_TRUE(dot_product);
  ASSERT_TRUE(cosine);
  EXPECT_NEAR(euclidean.value(), static_cast<double>(squared_l2), 1e-9);
  EXPECT_NEAR(dot_product.value(), -static_cast<double>(dot), 1e-10);
  const long double cosine_reference = 1.0L - dot / std::sqrt(left_norm * right_norm);
  EXPECT_NEAR(cosine.value(), static_cast<double>(cosine_reference), 1e-12);
}

TEST(DistanceTest, RejectsMismatchedDimensions) {
  constexpr std::array<float, 3> kLeft{1.0F, 2.0F, 3.0F};
  constexpr std::array<float, 2> kRight{1.0F, 2.0F};

  const auto result = wick::vector::distance(kLeft, kRight, DistanceMetric::kEuclidean);

  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, ErrorCode::kDimensionMismatch);
}

}  // namespace
