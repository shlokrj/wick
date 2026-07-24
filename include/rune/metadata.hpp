#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

#include "rune/result.hpp"

namespace rune {

inline constexpr std::size_t kMaxMetadataFields = 64;
inline constexpr std::size_t kMaxMetadataKeyBytes = 128;
inline constexpr std::size_t kMaxMetadataStringBytes = 4U << 10U;
inline constexpr std::size_t kMaxMetadataArrayElements = 256;
inline constexpr std::size_t kMaxMetadataBytes = 64U << 10U;
inline constexpr std::size_t kMaxFilterDepth = 8;
inline constexpr std::size_t kMaxFilterNodes = 64;

using MetadataScalar =
    std::variant<std::monostate, bool, std::int64_t, double, std::string>;
using MetadataArray = std::vector<MetadataScalar>;
using MetadataValue =
    std::variant<std::monostate, bool, std::int64_t, double, std::string,
                 MetadataArray>;
using Metadata = std::map<std::string, MetadataValue, std::less<>>;

enum class FilterOperator {
  kEqual,
  kNotEqual,
  kGreaterThan,
  kGreaterThanOrEqual,
  kLessThan,
  kLessThanOrEqual,
  kIn,
  kNotIn,
  kContains,
  kExists,
};

struct FilterPredicate {
  std::string field;
  FilterOperator operation{FilterOperator::kEqual};
  MetadataValue value;
};

enum class FilterKind {
  kPredicate,
  kAnd,
  kOr,
  kNot,
};

struct FilterExpression {
  FilterKind kind{FilterKind::kPredicate};
  FilterPredicate predicate;
  std::vector<FilterExpression> children;

  [[nodiscard]] static FilterExpression comparison(FilterPredicate predicate);
  [[nodiscard]] static FilterExpression all(
      std::vector<FilterExpression> children);
  [[nodiscard]] static FilterExpression any(
      std::vector<FilterExpression> children);
  [[nodiscard]] static FilterExpression negate(FilterExpression child);
};

[[nodiscard]] Status validate_metadata(const Metadata& metadata);
[[nodiscard]] Status validate_filter(const FilterExpression& filter);
[[nodiscard]] bool matches_filter(const Metadata& metadata,
                                  const FilterExpression& filter);

}  // namespace rune
