#include "wick/metadata.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "wick/error.hpp"
#include "wick/result.hpp"

namespace wick {
namespace {

Error invalid_metadata(std::string message) {
  return {ErrorCode::kInvalidMetadata, std::move(message)};
}

Error invalid_filter(std::string message) {
  return {ErrorCode::kInvalidFilter, std::move(message)};
}

bool has_control_character(std::string_view text) {
  return std::ranges::any_of(text, [](char character) {
    const auto byte = static_cast<unsigned char>(character);
    return byte < 0x20U || byte == 0x7FU;
  });
}

bool is_valid_utf8(std::string_view text) {
  const auto* bytes =
      reinterpret_cast<const unsigned char*>(text.data());
  std::size_t index = 0;
  while (index < text.size()) {
    const auto first = bytes[index];
    if (first <= 0x7FU) {
      ++index;
      continue;
    }

    std::size_t continuation_count = 0;
    unsigned char second_minimum = 0x80U;
    unsigned char second_maximum = 0xBFU;
    if (first >= 0xC2U && first <= 0xDFU) {
      continuation_count = 1;
    } else if (first >= 0xE0U && first <= 0xEFU) {
      continuation_count = 2;
      if (first == 0xE0U) {
        second_minimum = 0xA0U;
      } else if (first == 0xEDU) {
        second_maximum = 0x9FU;
      }
    } else if (first >= 0xF0U && first <= 0xF4U) {
      continuation_count = 3;
      if (first == 0xF0U) {
        second_minimum = 0x90U;
      } else if (first == 0xF4U) {
        second_maximum = 0x8FU;
      }
    } else {
      return false;
    }

    if (index + continuation_count >= text.size()) {
      return false;
    }
    const auto second = bytes[index + 1U];
    if (second < second_minimum || second > second_maximum) {
      return false;
    }
    for (std::size_t offset = 2; offset <= continuation_count; ++offset) {
      const auto continuation = bytes[index + offset];
      if (continuation < 0x80U || continuation > 0xBFU) {
        return false;
      }
    }
    index += continuation_count + 1U;
  }
  return true;
}

Status validate_key(std::string_view key, ErrorCode code) {
  if (key.empty() || key.size() > kMaxMetadataKeyBytes) {
    return Status::failure(
        {code, "metadata field names must contain between 1 and " +
                   std::to_string(kMaxMetadataKeyBytes) + " bytes"});
  }
  if (has_control_character(key)) {
    return Status::failure(
        {code, "metadata field names must not contain control characters"});
  }
  if (!is_valid_utf8(key)) {
    return Status::failure(
        {code, "metadata field names must be valid UTF-8"});
  }
  return Status::success();
}

Status validate_scalar(const MetadataScalar& scalar, std::string_view field) {
  if (const auto* number = std::get_if<double>(&scalar);
      number != nullptr && !std::isfinite(*number)) {
    return Status::failure(
        invalid_metadata("metadata field '" + std::string(field) +
                         "' must contain only finite numbers"));
  }
  if (const auto* text = std::get_if<std::string>(&scalar);
      text != nullptr) {
    if (text->size() > kMaxMetadataStringBytes) {
      return Status::failure(
          invalid_metadata("metadata string in field '" + std::string(field) +
                           "' exceeds " +
                           std::to_string(kMaxMetadataStringBytes) + " bytes"));
    }
    if (!is_valid_utf8(*text)) {
      return Status::failure(
          invalid_metadata("metadata string in field '" + std::string(field) +
                           "' must be valid UTF-8"));
    }
  }
  return Status::success();
}

std::size_t scalar_size(const MetadataScalar& scalar) {
  if (const auto* text = std::get_if<std::string>(&scalar)) {
    return 1U + text->size();
  }
  return 1U + sizeof(std::uint64_t);
}

Status validate_value(const MetadataValue& value, std::string_view field,
                      std::size_t& size) {
  if (const auto* array = std::get_if<MetadataArray>(&value)) {
    if (array->size() > kMaxMetadataArrayElements) {
      return Status::failure(
          invalid_metadata("metadata array in field '" + std::string(field) +
                           "' exceeds " +
                           std::to_string(kMaxMetadataArrayElements) +
                           " elements"));
    }
    size += sizeof(std::uint32_t);
    for (const auto& element : *array) {
      const auto status = validate_scalar(element, field);
      if (!status) {
        return status;
      }
      size += scalar_size(element);
    }
    return Status::success();
  }

  MetadataScalar scalar;
  std::visit(
      [&scalar](const auto& item) {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (!std::is_same_v<Item, MetadataArray>) {
          scalar = item;
        }
      },
      value);
  const auto status = validate_scalar(scalar, field);
  if (!status) {
    return status;
  }
  size += scalar_size(scalar);
  return Status::success();
}

bool is_numeric(const MetadataValue& value) {
  return std::holds_alternative<std::int64_t>(value) ||
         std::holds_alternative<double>(value);
}

bool is_scalar(const MetadataValue& value) {
  return !std::holds_alternative<MetadataArray>(value);
}

int compare_integer_to_double(std::int64_t integer, double floating) {
  constexpr double kInt64Minimum = -9'223'372'036'854'775'808.0;
  constexpr double kInt64UpperBound = 9'223'372'036'854'775'808.0;
  if (std::isnan(floating)) {
    return 1;
  }
  if (floating < kInt64Minimum) {
    return 1;
  }
  if (floating >= kInt64UpperBound) {
    return -1;
  }
  const auto truncated = static_cast<std::int64_t>(floating);
  if (integer < truncated) {
    return -1;
  }
  if (integer > truncated) {
    return 1;
  }
  const auto truncated_as_double = static_cast<double>(truncated);
  if (truncated_as_double < floating) {
    return -1;
  }
  if (truncated_as_double > floating) {
    return 1;
  }
  return 0;
}

std::optional<int> numeric_compare(const MetadataValue& left,
                                   const MetadataValue& right) {
  if (const auto* left_integer = std::get_if<std::int64_t>(&left)) {
    if (const auto* right_integer = std::get_if<std::int64_t>(&right)) {
      return (*left_integer > *right_integer) -
             (*left_integer < *right_integer);
    }
    if (const auto* right_floating = std::get_if<double>(&right)) {
      return compare_integer_to_double(*left_integer, *right_floating);
    }
  }
  if (const auto* left_floating = std::get_if<double>(&left)) {
    if (const auto* right_floating = std::get_if<double>(&right)) {
      return (*left_floating > *right_floating) -
             (*left_floating < *right_floating);
    }
    if (const auto* right_integer = std::get_if<std::int64_t>(&right)) {
      return -compare_integer_to_double(*right_integer, *left_floating);
    }
  }
  return std::nullopt;
}

bool scalar_compatible(const MetadataScalar& left,
                       const MetadataScalar& right) {
  const bool left_numeric =
      std::holds_alternative<std::int64_t>(left) ||
      std::holds_alternative<double>(left);
  const bool right_numeric =
      std::holds_alternative<std::int64_t>(right) ||
      std::holds_alternative<double>(right);
  return (left_numeric && right_numeric) || left.index() == right.index();
}

bool scalar_equal(const MetadataScalar& left, const MetadataScalar& right) {
  if (const auto* left_integer = std::get_if<std::int64_t>(&left)) {
    if (const auto* right_floating = std::get_if<double>(&right)) {
      return compare_integer_to_double(*left_integer, *right_floating) == 0;
    }
  }
  if (const auto* left_floating = std::get_if<double>(&left)) {
    if (const auto* right_integer = std::get_if<std::int64_t>(&right)) {
      return compare_integer_to_double(*right_integer, *left_floating) == 0;
    }
  }
  return left == right;
}

MetadataScalar to_scalar(const MetadataValue& value) {
  MetadataScalar scalar;
  std::visit(
      [&scalar](const auto& item) {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (!std::is_same_v<Item, MetadataArray>) {
          scalar = item;
        }
      },
      value);
  return scalar;
}

bool value_equal(const MetadataValue& left, const MetadataValue& right) {
  const auto* left_array = std::get_if<MetadataArray>(&left);
  const auto* right_array = std::get_if<MetadataArray>(&right);
  if (left_array != nullptr || right_array != nullptr) {
    if (left_array == nullptr || right_array == nullptr ||
        left_array->size() != right_array->size()) {
      return false;
    }
    for (std::size_t index = 0; index < left_array->size(); ++index) {
      if (!scalar_equal((*left_array)[index], (*right_array)[index])) {
        return false;
      }
    }
    return true;
  }
  return scalar_equal(to_scalar(left), to_scalar(right));
}

bool value_compatible(const MetadataValue& left, const MetadataValue& right) {
  if (std::holds_alternative<MetadataArray>(left) ||
      std::holds_alternative<MetadataArray>(right)) {
    return std::holds_alternative<MetadataArray>(left) &&
           std::holds_alternative<MetadataArray>(right);
  }
  return scalar_compatible(to_scalar(left), to_scalar(right));
}

Status validate_predicate(const FilterPredicate& predicate) {
  const auto key_status = validate_key(predicate.field, ErrorCode::kInvalidFilter);
  if (!key_status) {
    return key_status;
  }
  std::size_t value_size = 0;
  const auto value_status =
      validate_value(predicate.value, predicate.field, value_size);
  if (!value_status) {
    return Status::failure(invalid_filter(value_status.error().message));
  }

  switch (predicate.operation) {
    case FilterOperator::kEqual:
    case FilterOperator::kNotEqual:
      return Status::success();
    case FilterOperator::kGreaterThan:
    case FilterOperator::kGreaterThanOrEqual:
    case FilterOperator::kLessThan:
    case FilterOperator::kLessThanOrEqual:
      if (!is_numeric(predicate.value)) {
        return Status::failure(
            invalid_filter("ordered comparisons require a numeric value"));
      }
      return Status::success();
    case FilterOperator::kIn:
    case FilterOperator::kNotIn:
      if (!std::holds_alternative<MetadataArray>(predicate.value)) {
        return Status::failure(
            invalid_filter("in and not_in require an array value"));
      }
      return Status::success();
    case FilterOperator::kContains:
      if (!is_scalar(predicate.value)) {
        return Status::failure(
            invalid_filter("contains requires a primitive value"));
      }
      return Status::success();
    case FilterOperator::kExists:
      if (!std::holds_alternative<bool>(predicate.value)) {
        return Status::failure(
            invalid_filter("exists requires a boolean value"));
      }
      return Status::success();
  }
  return Status::failure(invalid_filter("filter operator is invalid"));
}

Status validate_filter_node(const FilterExpression& filter, std::size_t depth,
                            std::size_t& nodes) {
  ++nodes;
  if (nodes > kMaxFilterNodes) {
    return Status::failure(
        invalid_filter("filter exceeds the maximum node count"));
  }
  if (depth > kMaxFilterDepth) {
    return Status::failure(
        invalid_filter("filter exceeds the maximum nesting depth"));
  }

  if (filter.kind == FilterKind::kPredicate) {
    if (!filter.children.empty()) {
      return Status::failure(
          invalid_filter("predicate filter must not contain child nodes"));
    }
    return validate_predicate(filter.predicate);
  }

  const std::size_t required_children =
      filter.kind == FilterKind::kNot ? 1U : 0U;
  if ((required_children == 1U && filter.children.size() != 1U) ||
      (required_children == 0U && filter.children.empty())) {
    return Status::failure(
        invalid_filter(filter.kind == FilterKind::kNot
                           ? "not requires exactly one child"
                           : "and and or require at least one child"));
  }
  for (const auto& child : filter.children) {
    const auto status = validate_filter_node(child, depth + 1U, nodes);
    if (!status) {
      return status;
    }
  }
  return Status::success();
}

bool predicate_matches(const Metadata& metadata,
                       const FilterPredicate& predicate) {
  const auto iterator = metadata.find(predicate.field);
  const bool exists = iterator != metadata.end();
  if (predicate.operation == FilterOperator::kExists) {
    return exists == std::get<bool>(predicate.value);
  }
  if (!exists) {
    return false;
  }

  const MetadataValue& record_value = iterator->second;
  switch (predicate.operation) {
    case FilterOperator::kEqual:
      return value_compatible(record_value, predicate.value) &&
             value_equal(record_value, predicate.value);
    case FilterOperator::kNotEqual:
      return value_compatible(record_value, predicate.value) &&
             !value_equal(record_value, predicate.value);
    case FilterOperator::kGreaterThan:
    case FilterOperator::kGreaterThanOrEqual:
    case FilterOperator::kLessThan:
    case FilterOperator::kLessThanOrEqual: {
      const auto comparison =
          numeric_compare(record_value, predicate.value);
      if (!comparison) {
        return false;
      }
      if (predicate.operation == FilterOperator::kGreaterThan) {
        return *comparison > 0;
      }
      if (predicate.operation == FilterOperator::kGreaterThanOrEqual) {
        return *comparison >= 0;
      }
      if (predicate.operation == FilterOperator::kLessThan) {
        return *comparison < 0;
      }
      return *comparison <= 0;
    }
    case FilterOperator::kIn:
    case FilterOperator::kNotIn: {
      if (!is_scalar(record_value)) {
        return false;
      }
      const auto& candidates = std::get<MetadataArray>(predicate.value);
      const auto scalar = to_scalar(record_value);
      bool compatible = false;
      const bool contained = std::ranges::any_of(
          candidates, [&scalar, &compatible](const MetadataScalar& candidate) {
            if (!scalar_compatible(scalar, candidate)) {
              return false;
            }
            compatible = true;
            return scalar_equal(scalar, candidate);
          });
      if (!compatible) {
        return false;
      }
      return predicate.operation == FilterOperator::kIn ? contained : !contained;
    }
    case FilterOperator::kContains: {
      if (const auto* text = std::get_if<std::string>(&record_value)) {
        const auto* fragment = std::get_if<std::string>(&predicate.value);
        return fragment != nullptr && text->find(*fragment) != std::string::npos;
      }
      const auto* array = std::get_if<MetadataArray>(&record_value);
      if (array == nullptr || !is_scalar(predicate.value)) {
        return false;
      }
      const auto expected = to_scalar(predicate.value);
      return std::ranges::any_of(
          *array, [&expected](const MetadataScalar& element) {
            return scalar_equal(element, expected);
          });
    }
    case FilterOperator::kExists:
      return false;
  }
  return false;
}

}  // namespace

FilterExpression FilterExpression::comparison(FilterPredicate predicate) {
  return {
      .kind = FilterKind::kPredicate,
      .predicate = std::move(predicate),
      .children = {},
  };
}

FilterExpression FilterExpression::all(
    std::vector<FilterExpression> children) {
  return {
      .kind = FilterKind::kAnd,
      .predicate = {},
      .children = std::move(children),
  };
}

FilterExpression FilterExpression::any(
    std::vector<FilterExpression> children) {
  return {
      .kind = FilterKind::kOr,
      .predicate = {},
      .children = std::move(children),
  };
}

FilterExpression FilterExpression::negate(FilterExpression child) {
  std::vector<FilterExpression> children;
  children.push_back(std::move(child));
  return {
      .kind = FilterKind::kNot,
      .predicate = {},
      .children = std::move(children),
  };
}

Status validate_metadata(const Metadata& metadata) {
  if (metadata.size() > kMaxMetadataFields) {
    return Status::failure(
        invalid_metadata("metadata exceeds the maximum field count"));
  }

  std::size_t size = sizeof(std::uint32_t);
  for (const auto& [key, value] : metadata) {
    const auto key_status = validate_key(key, ErrorCode::kInvalidMetadata);
    if (!key_status) {
      return key_status;
    }
    size += sizeof(std::uint32_t) + key.size();
    const auto value_status = validate_value(value, key, size);
    if (!value_status) {
      return value_status;
    }
    if (size > kMaxMetadataBytes) {
      return Status::failure(
          invalid_metadata("metadata exceeds the maximum logical size"));
    }
  }
  return Status::success();
}

Status validate_filter(const FilterExpression& filter) {
  std::size_t nodes = 0;
  return validate_filter_node(filter, 1, nodes);
}

bool matches_filter(const Metadata& metadata,
                    const FilterExpression& filter) {
  switch (filter.kind) {
    case FilterKind::kPredicate:
      return predicate_matches(metadata, filter.predicate);
    case FilterKind::kAnd:
      return std::ranges::all_of(filter.children, [&metadata](const auto& child) {
        return matches_filter(metadata, child);
      });
    case FilterKind::kOr:
      return std::ranges::any_of(filter.children, [&metadata](const auto& child) {
        return matches_filter(metadata, child);
      });
    case FilterKind::kNot:
      return !matches_filter(metadata, filter.children.front());
  }
  return false;
}

}  // namespace wick
