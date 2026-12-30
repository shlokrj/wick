#include "wick/vector/distance.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

#include "wick/vector/validation.hpp"

namespace wick::vector {
namespace {

double dot_product(std::span<const float> left, std::span<const float> right) noexcept {
  double sum = 0.0;
  for (std::size_t index = 0; index < left.size(); ++index) {
    sum += static_cast<double>(left[index]) * static_cast<double>(right[index]);
  }
  return sum;
}

double squared_norm(std::span<const float> values) noexcept {
  return dot_product(values, values);
}

}  // namespace

Result<double> distance(std::span<const float> left, std::span<const float> right,
                        DistanceMetric metric) {
  const auto left_status = validate_vector(left, right.size(), metric);
  if (!left_status) {
    return Result<double>::failure(left_status.error());
  }

  const auto right_status = validate_vector(right, left.size(), metric);
  if (!right_status) {
    return Result<double>::failure(right_status.error());
  }

  return Result<double>::success(distance_unchecked(left, right, metric));
}

double distance_unchecked(std::span<const float> left, std::span<const float> right,
                          DistanceMetric metric) noexcept {
  switch (metric) {
    case DistanceMetric::kCosine: {
      const double similarity =
          dot_product(left, right) / std::sqrt(squared_norm(left) * squared_norm(right));
      return 1.0 - std::clamp(similarity, -1.0, 1.0);
    }
    case DistanceMetric::kEuclidean: {
      double sum = 0.0;
      for (std::size_t index = 0; index < left.size(); ++index) {
        const double difference =
            static_cast<double>(left[index]) - static_cast<double>(right[index]);
        sum += difference * difference;
      }
      return sum;
    }
    case DistanceMetric::kDotProduct:
      return -dot_product(left, right);
  }

  return 0.0;
}

}  // namespace wick::vector
