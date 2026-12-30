#include <gtest/gtest.h>

#include <array>
#include <limits>

#include "wick/error.hpp"
#include "wick/vector/distance.hpp"
#include "wick/vector/validation.hpp"

namespace {

using wick::ErrorCode;
using wick::vector::DistanceMetric;

TEST(VectorValidationTest, AcceptsFiniteVectorWithExpectedDimensions) {
  constexpr std::array<float, 3> kValues{1.0F, -2.0F, 0.0F};

  const auto status = wick::vector::validate_vector(kValues, 3, DistanceMetric::kEuclidean);

  EXPECT_TRUE(status);
}

TEST(VectorValidationTest, RejectsDimensionMismatch) {
  constexpr std::array<float, 2> kValues{1.0F, 2.0F};

  const auto status = wick::vector::validate_vector(kValues, 3, DistanceMetric::kEuclidean);

  ASSERT_FALSE(status);
  EXPECT_EQ(status.error().code, ErrorCode::kDimensionMismatch);
}

TEST(VectorValidationTest, RejectsEmptyVector) {
  constexpr std::array<float, 0> kValues{};

  const auto status = wick::vector::validate_vector(kValues, 0, DistanceMetric::kEuclidean);

  ASSERT_FALSE(status);
  EXPECT_EQ(status.error().code, ErrorCode::kInvalidArgument);
}

TEST(VectorValidationTest, RejectsNaNAndInfinity) {
  constexpr std::array<float, 2> kNanValues{1.0F, std::numeric_limits<float>::quiet_NaN()};
  constexpr std::array<float, 2> kInfiniteValues{1.0F,
                                                 std::numeric_limits<float>::infinity()};

  const auto nan_status =
      wick::vector::validate_vector(kNanValues, 2, DistanceMetric::kEuclidean);
  const auto infinite_status =
      wick::vector::validate_vector(kInfiniteValues, 2, DistanceMetric::kDotProduct);

  ASSERT_FALSE(nan_status);
  ASSERT_FALSE(infinite_status);
  EXPECT_EQ(nan_status.error().code, ErrorCode::kNonFiniteVector);
  EXPECT_EQ(infinite_status.error().code, ErrorCode::kNonFiniteVector);
}

TEST(VectorValidationTest, RejectsZeroNormOnlyForCosine) {
  constexpr std::array<float, 3> kZero{};

  const auto cosine = wick::vector::validate_vector(kZero, 3, DistanceMetric::kCosine);
  const auto euclidean = wick::vector::validate_vector(kZero, 3, DistanceMetric::kEuclidean);
  const auto dot_product = wick::vector::validate_vector(kZero, 3, DistanceMetric::kDotProduct);

  ASSERT_FALSE(cosine);
  EXPECT_EQ(cosine.error().code, ErrorCode::kZeroNormVector);
  EXPECT_TRUE(euclidean);
  EXPECT_TRUE(dot_product);
}

}  // namespace
