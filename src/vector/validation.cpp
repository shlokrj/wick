#include "rune/vector/validation.hpp"

#include <cmath>
#include <cstddef>
#include <string>

namespace rune::vector {

Status validate_vector(std::span<const float> values, std::size_t expected_dimensions,
                       DistanceMetric metric) {
  if (values.size() != expected_dimensions) {
    return Status::failure(
        {ErrorCode::kDimensionMismatch,
         "expected " + std::to_string(expected_dimensions) + " dimensions but received " +
             std::to_string(values.size())});
  }

  if (values.empty()) {
    return Status::failure(
        {ErrorCode::kInvalidArgument, "vector dimensions must be greater than zero"});
  }

  double squared_norm = 0.0;
  for (std::size_t index = 0; index < values.size(); ++index) {
    const float value = values[index];
    if (!std::isfinite(value)) {
      return Status::failure({ErrorCode::kNonFiniteVector,
                              "vector element at index " + std::to_string(index) +
                                  " must be finite"});
    }
    squared_norm += static_cast<double>(value) * static_cast<double>(value);
  }

  if (metric == DistanceMetric::kCosine && squared_norm == 0.0) {
    return Status::failure(
        {ErrorCode::kZeroNormVector, "cosine distance is undefined for a zero-norm vector"});
  }

  return Status::success();
}

}  // namespace rune::vector
