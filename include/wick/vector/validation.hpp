#pragma once

#include <cstddef>
#include <span>

#include "wick/result.hpp"
#include "wick/vector/distance.hpp"

namespace wick::vector {

[[nodiscard]] Status validate_vector(std::span<const float> values,
                                     std::size_t expected_dimensions,
                                     DistanceMetric metric);

}  // namespace wick::vector
