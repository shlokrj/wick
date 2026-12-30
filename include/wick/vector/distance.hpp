#pragma once

#include <span>
#include <string_view>

#include "wick/result.hpp"

namespace wick::vector {

enum class DistanceMetric {
  kCosine,
  kEuclidean,
  kDotProduct,
};

[[nodiscard]] constexpr bool is_valid(DistanceMetric metric) noexcept {
  switch (metric) {
    case DistanceMetric::kCosine:
    case DistanceMetric::kEuclidean:
    case DistanceMetric::kDotProduct:
      return true;
  }

  return false;
}

[[nodiscard]] constexpr std::string_view to_string(DistanceMetric metric) noexcept {
  switch (metric) {
    case DistanceMetric::kCosine:
      return "cosine";
    case DistanceMetric::kEuclidean:
      return "euclidean";
    case DistanceMetric::kDotProduct:
      return "dot_product";
  }

  return "unknown";
}

// Returns a lower-is-better distance after validating both vectors.
[[nodiscard]] Result<double> distance(std::span<const float> left, std::span<const float> right,
                                      DistanceMetric metric);

// Preconditions: vectors have equal, non-zero dimensions and finite elements.
// For cosine distance, both vectors also have non-zero norms.
[[nodiscard]] double distance_unchecked(std::span<const float> left,
                                        std::span<const float> right,
                                        DistanceMetric metric) noexcept;

}  // namespace wick::vector
