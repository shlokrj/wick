#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "wick/error.hpp"
#include "wick/metadata.hpp"

namespace {

wick::FilterExpression predicate(std::string field,
                                 wick::FilterOperator operation,
                                 wick::MetadataValue value) {
  return wick::FilterExpression::comparison({
      .field = std::move(field),
      .operation = operation,
      .value = std::move(value),
  });
}

wick::Metadata sample_metadata() {
  return {
      {"active", true},
      {"field", std::string("marine biology")},
      {"nil", std::monostate{}},
      {"score", 9.5},
      {"tags", wick::MetadataArray{std::string("biology"),
                                    std::string("vision")}},
      {"year", std::int64_t{2025}},
  };
}

TEST(MetadataTest, AcceptsEverySupportedValueType) {
  const wick::Metadata metadata{
      {"null", std::monostate{}},
      {"boolean", true},
      {"integer", std::int64_t{42}},
      {"floating", 4.5},
      {"string", std::string("value")},
      {"array", wick::MetadataArray{std::monostate{}, true,
                                     std::int64_t{7}, 3.5,
                                     std::string("tag")}},
  };

  EXPECT_TRUE(wick::validate_metadata(metadata));
}

TEST(MetadataTest, RejectsInvalidKeysNumbersStringsArraysAndFieldCounts) {
  const wick::Metadata invalid_key{{"", true}};
  const wick::Metadata non_finite{
      {"score", std::numeric_limits<double>::infinity()}};
  const wick::Metadata long_string{
      {"text", std::string(wick::kMaxMetadataStringBytes + 1U, 'x')}};
  const wick::Metadata long_array{
      {"tags", wick::MetadataArray(wick::kMaxMetadataArrayElements + 1U,
                                    std::int64_t{1})}};
  const wick::Metadata invalid_utf8{
      {"text", std::string("\xC3\x28", 2)}};
  wick::Metadata many_fields;
  for (std::size_t index = 0; index < wick::kMaxMetadataFields + 1U; ++index) {
    many_fields.emplace("field-" + std::to_string(index), true);
  }

  const std::array<const wick::Metadata*, 6> invalid{
      &invalid_key, &non_finite, &long_string,
      &long_array, &invalid_utf8, &many_fields};
  for (const auto* metadata : invalid) {
    const auto status = wick::validate_metadata(*metadata);
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, wick::ErrorCode::kInvalidMetadata);
  }
}

TEST(FilterTest, EvaluatesEqualityAndInequalityWithNumericCoercion) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(wick::matches_filter(
      metadata, predicate("year", wick::FilterOperator::kEqual, 2025.0)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("field", wick::FilterOperator::kNotEqual,
                std::string("physics"))));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kEqual,
                std::string("2025"))));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("missing", wick::FilterOperator::kNotEqual,
                std::string("anything"))));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kNotEqual,
                std::string("2025"))));
}

TEST(FilterTest, ComparesLargeIntegersWithoutFloatingPointRounding) {
  const wick::Metadata metadata{
      {"value", std::int64_t{9'007'199'254'740'993}}};

  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("value", wick::FilterOperator::kEqual,
                9'007'199'254'740'992.0)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("value", wick::FilterOperator::kGreaterThan,
                9'007'199'254'740'992.0)));
}

TEST(FilterTest, EvaluatesEveryOrderedComparison) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kGreaterThan,
                std::int64_t{2024})));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kGreaterThanOrEqual, 2025.0)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("score", wick::FilterOperator::kLessThan, 10.0)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("score", wick::FilterOperator::kLessThanOrEqual, 9.5)));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("field", wick::FilterOperator::kGreaterThan,
                std::int64_t{1})));
}

TEST(FilterTest, EvaluatesMembershipWithoutMatchingMissingFields) {
  const auto metadata = sample_metadata();
  const wick::MetadataArray years{std::int64_t{2024}, 2025.0};
  const wick::MetadataArray excluded{std::int64_t{2021}, std::int64_t{2022}};

  EXPECT_TRUE(wick::matches_filter(
      metadata, predicate("year", wick::FilterOperator::kIn, years)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kNotIn, excluded)));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("missing", wick::FilterOperator::kNotIn, excluded)));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kNotIn,
                wick::MetadataArray{std::string("2025")})));
}

TEST(FilterTest, EvaluatesStringAndArrayContains) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("field", wick::FilterOperator::kContains,
                std::string("biology"))));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("tags", wick::FilterOperator::kContains,
                std::string("vision"))));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("tags", wick::FilterOperator::kContains,
                std::string("physics"))));
}

TEST(FilterTest, EvaluatesFieldPresenceAndAbsence) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("year", wick::FilterOperator::kExists, true)));
  EXPECT_TRUE(wick::matches_filter(
      metadata,
      predicate("missing", wick::FilterOperator::kExists, false)));
  EXPECT_FALSE(wick::matches_filter(
      metadata,
      predicate("missing", wick::FilterOperator::kExists, true)));
}

TEST(FilterTest, EvaluatesNestedLogicalExpressions) {
  const auto metadata = sample_metadata();
  auto filter = wick::FilterExpression::all({
      predicate("active", wick::FilterOperator::kEqual, true),
      wick::FilterExpression::any({
          predicate("year", wick::FilterOperator::kGreaterThanOrEqual,
                    std::int64_t{2025}),
          predicate("featured", wick::FilterOperator::kEqual, true),
      }),
      wick::FilterExpression::negate(
          predicate("field", wick::FilterOperator::kEqual,
                    std::string("physics"))),
  });

  ASSERT_TRUE(wick::validate_filter(filter));
  EXPECT_TRUE(wick::matches_filter(metadata, filter));
}

TEST(FilterTest, RejectsInvalidOperatorValuesAndLogicalShapes) {
  const auto ordered_string =
      predicate("year", wick::FilterOperator::kGreaterThan,
                std::string("2024"));
  const auto scalar_in =
      predicate("year", wick::FilterOperator::kIn, std::int64_t{2025});
  const auto array_contains =
      predicate("tags", wick::FilterOperator::kContains,
                wick::MetadataArray{std::string("vision")});
  const auto non_boolean_exists =
      predicate("year", wick::FilterOperator::kExists, std::int64_t{1});
  const auto empty_and = wick::FilterExpression::all({});

  for (const auto* filter : {&ordered_string, &scalar_in, &array_contains,
                             &non_boolean_exists, &empty_and}) {
    const auto status = wick::validate_filter(*filter);
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, wick::ErrorCode::kInvalidFilter);
  }
}

TEST(FilterTest, EnforcesDepthAndNodeLimits) {
  auto too_deep =
      predicate("year", wick::FilterOperator::kEqual, std::int64_t{2025});
  for (std::size_t depth = 0; depth < wick::kMaxFilterDepth; ++depth) {
    too_deep = wick::FilterExpression::negate(std::move(too_deep));
  }
  std::vector<wick::FilterExpression> children;
  children.reserve(wick::kMaxFilterNodes + 1U);
  for (std::size_t index = 0; index < wick::kMaxFilterNodes + 1U; ++index) {
    children.push_back(
        predicate("year", wick::FilterOperator::kEqual,
                  static_cast<std::int64_t>(index)));
  }
  const auto too_many = wick::FilterExpression::all(std::move(children));

  EXPECT_FALSE(wick::validate_filter(too_deep));
  EXPECT_FALSE(wick::validate_filter(too_many));
}

}  // namespace
