#pragma once

#include <cstddef>
#include <span>

#include "rune/result.hpp"
#include "rune/vector/distance.hpp"

namespace rune::vector {

[[nodiscard]] Status validate_vector(std::span<const float> values,
                                     std::size_t expected_dimensions,
                                     DistanceMetric metric);

}  // namespace rune::vector
