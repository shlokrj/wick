#include "metadata_json.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "rune/error.hpp"
#include "rune/metadata.hpp"
#include "rune/result.hpp"

namespace rune::api {
namespace {

using Json = nlohmann::json;

Error invalid(ErrorCode code, std::string message) {
  return {code, std::move(message)};
}

Result<MetadataScalar> parse_scalar(const Json& value, ErrorCode code) {
  try {
    if (value.is_null()) {
      return Result<MetadataScalar>::success(std::monostate{});
    }
    if (value.is_boolean()) {
      return Result<MetadataScalar>::success(value.get<bool>());
    }
    if (value.is_number_integer()) {
      return Result<MetadataScalar>::success(value.get<std::int64_t>());
    }
    if (value.is_number_unsigned()) {
      const auto number = value.get<std::uint64_t>();
      if (number >
          static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        return Result<MetadataScalar>::failure(
            invalid(code, "integer value exceeds int64 range"));
      }
      return Result<MetadataScalar>::success(
          static_cast<std::int64_t>(number));
    }
    if (value.is_number_float()) {
      return Result<MetadataScalar>::success(value.get<double>());
    }
    if (value.is_string()) {
      return Result<MetadataScalar>::success(value.get<std::string>());
    }
  } catch (const Json::exception&) {
    return Result<MetadataScalar>::failure(
        invalid(code, "metadata value is out of range"));
  }
  return Result<MetadataScalar>::failure(
      invalid(code, "metadata values must be primitive or arrays of primitives"));
}

Result<MetadataValue> parse_value(const Json& value, ErrorCode code) {
  if (value.is_array()) {
    if (value.size() > kMaxMetadataArrayElements) {
      return Result<MetadataValue>::failure(
          invalid(code, "metadata array exceeds the maximum element count"));
    }
    MetadataArray array;
    array.reserve(value.size());
    for (const auto& element : value) {
      if (element.is_array() || element.is_object()) {
        return Result<MetadataValue>::failure(
            invalid(code, "metadata arrays may contain only primitive values"));
      }
      auto scalar = parse_scalar(element, code);
      if (!scalar) {
        return Result<MetadataValue>::failure(scalar.error());
      }
      array.push_back(std::move(scalar).value());
    }
    return Result<MetadataValue>::success(std::move(array));
  }
  auto scalar = parse_scalar(value, code);
  if (!scalar) {
    return Result<MetadataValue>::failure(scalar.error());
  }
  return std::visit(
      [](auto&& item) {
        return Result<MetadataValue>::success(
            MetadataValue(std::forward<decltype(item)>(item)));
      },
      std::move(scalar).value());
}

Result<FilterOperator> parse_operator(std::string_view operation) {
  if (operation == "eq") {
    return Result<FilterOperator>::success(FilterOperator::kEqual);
  }
  if (operation == "neq") {
    return Result<FilterOperator>::success(FilterOperator::kNotEqual);
  }
  if (operation == "gt") {
    return Result<FilterOperator>::success(FilterOperator::kGreaterThan);
  }
  if (operation == "gte") {
    return Result<FilterOperator>::success(
        FilterOperator::kGreaterThanOrEqual);
  }
  if (operation == "lt") {
    return Result<FilterOperator>::success(FilterOperator::kLessThan);
  }
  if (operation == "lte") {
    return Result<FilterOperator>::success(FilterOperator::kLessThanOrEqual);
  }
  if (operation == "in") {
    return Result<FilterOperator>::success(FilterOperator::kIn);
  }
  if (operation == "not_in") {
    return Result<FilterOperator>::success(FilterOperator::kNotIn);
  }
  if (operation == "contains") {
    return Result<FilterOperator>::success(FilterOperator::kContains);
  }
  if (operation == "exists") {
    return Result<FilterOperator>::success(FilterOperator::kExists);
  }
  return Result<FilterOperator>::failure(
      invalid(ErrorCode::kInvalidFilter,
              "filter operator must be one of: eq, neq, gt, gte, lt, lte, "
              "in, not_in, contains, exists"));
}

Result<FilterExpression> parse_filter_node(const Json& value,
                                           std::size_t depth,
                                           std::size_t& nodes) {
  ++nodes;
  if (nodes > kMaxFilterNodes) {
    return Result<FilterExpression>::failure(
        invalid(ErrorCode::kInvalidFilter,
                "filter exceeds the maximum node count"));
  }
  if (depth > kMaxFilterDepth) {
    return Result<FilterExpression>::failure(
        invalid(ErrorCode::kInvalidFilter,
                "filter exceeds the maximum nesting depth"));
  }
  if (!value.is_object()) {
    return Result<FilterExpression>::failure(
        invalid(ErrorCode::kInvalidFilter,
                "each filter node must be an object"));
  }

  const bool has_and = value.contains("and");
  const bool has_or = value.contains("or");
  const bool has_not = value.contains("not");
  const std::size_t logical_fields =
      static_cast<std::size_t>(has_and) + static_cast<std::size_t>(has_or) +
      static_cast<std::size_t>(has_not);
  if (logical_fields != 0U) {
    if (logical_fields != 1U || value.size() != 1U) {
      return Result<FilterExpression>::failure(
          invalid(ErrorCode::kInvalidFilter,
                  "logical filter nodes must contain exactly one operator"));
    }
    if (has_not) {
      auto child = parse_filter_node(value.at("not"), depth + 1U, nodes);
      if (!child) {
        return Result<FilterExpression>::failure(child.error());
      }
      return Result<FilterExpression>::success(
          FilterExpression::negate(std::move(child).value()));
    }

    const Json& array = has_and ? value.at("and") : value.at("or");
    if (!array.is_array() || array.empty()) {
      return Result<FilterExpression>::failure(
          invalid(ErrorCode::kInvalidFilter,
                  "and and or require a non-empty array"));
    }
    if (array.size() > kMaxFilterNodes) {
      return Result<FilterExpression>::failure(
          invalid(ErrorCode::kInvalidFilter,
                  "filter exceeds the maximum node count"));
    }
    std::vector<FilterExpression> children;
    children.reserve(array.size());
    for (const auto& child_value : array) {
      auto child = parse_filter_node(child_value, depth + 1U, nodes);
      if (!child) {
        return Result<FilterExpression>::failure(child.error());
      }
      children.push_back(std::move(child).value());
    }
    return Result<FilterExpression>::success(
        has_and ? FilterExpression::all(std::move(children))
                : FilterExpression::any(std::move(children)));
  }

  if (value.size() != 3U || !value.contains("field") ||
      !value.contains("operator") || !value.contains("value")) {
    return Result<FilterExpression>::failure(
        invalid(ErrorCode::kInvalidFilter,
                "predicate filters require only field, operator, and value"));
  }
  if (!value.at("field").is_string() ||
      !value.at("operator").is_string()) {
    return Result<FilterExpression>::failure(
        invalid(ErrorCode::kInvalidFilter,
                "filter field and operator must be strings"));
  }
  auto operation =
      parse_operator(value.at("operator").get<std::string>());
  if (!operation) {
    return Result<FilterExpression>::failure(operation.error());
  }
  auto operand = parse_value(value.at("value"), ErrorCode::kInvalidFilter);
  if (!operand) {
    return Result<FilterExpression>::failure(operand.error());
  }
  return Result<FilterExpression>::success(FilterExpression::comparison({
      .field = value.at("field").get<std::string>(),
      .operation = operation.value(),
      .value = std::move(operand).value(),
  }));
}

Json scalar_json(const MetadataScalar& scalar) {
  return std::visit(
      [](const auto& item) -> Json {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Item, std::monostate>) {
          return nullptr;
        } else {
          return item;
        }
      },
      scalar);
}

Json value_json(const MetadataValue& value) {
  if (const auto* array = std::get_if<MetadataArray>(&value)) {
    Json result = Json::array();
    for (const auto& element : *array) {
      result.push_back(scalar_json(element));
    }
    return result;
  }
  return std::visit(
      [](const auto& item) -> Json {
        using Item = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Item, std::monostate>) {
          return nullptr;
        } else if constexpr (std::is_same_v<Item, MetadataArray>) {
          return Json::array();
        } else {
          return item;
        }
      },
      value);
}

}  // namespace

Result<Metadata> parse_metadata_json(const Json& value) {
  if (!value.is_object()) {
    return Result<Metadata>::failure(
        invalid(ErrorCode::kInvalidMetadata,
                "metadata must be a JSON object"));
  }
  if (value.size() > kMaxMetadataFields) {
    return Result<Metadata>::failure(
        invalid(ErrorCode::kInvalidMetadata,
                "metadata exceeds the maximum field count"));
  }
  Metadata metadata;
  for (const auto& [key, field_value] : value.items()) {
    auto parsed = parse_value(field_value, ErrorCode::kInvalidMetadata);
    if (!parsed) {
      return Result<Metadata>::failure(parsed.error());
    }
    metadata.emplace(key, std::move(parsed).value());
  }
  const auto validation = validate_metadata(metadata);
  if (!validation) {
    return Result<Metadata>::failure(validation.error());
  }
  return Result<Metadata>::success(std::move(metadata));
}

Result<FilterExpression> parse_filter_json(const Json& value) {
  std::size_t nodes = 0;
  auto parsed = parse_filter_node(value, 1, nodes);
  if (!parsed) {
    return parsed;
  }
  const auto validation = validate_filter(parsed.value());
  if (!validation) {
    return Result<FilterExpression>::failure(validation.error());
  }
  return parsed;
}

Json metadata_json(const Metadata& metadata) {
  Json object = Json::object();
  for (const auto& [key, value] : metadata) {
    object[key] = value_json(value);
  }
  return object;
}

}  // namespace rune::api
