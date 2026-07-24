#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "rune/error.hpp"
#include "rune/metadata.hpp"

namespace {

rune::FilterExpression predicate(std::string field,
                                 rune::FilterOperator operation,
                                 rune::MetadataValue value) {
  return rune::FilterExpression::comparison({
      .field = std::move(field),
      .operation = operation,
      .value = std::move(value),
  });
}

rune::Metadata sample_metadata() {
  return {
      {"active", true},
      {"field", std::string("marine biology")},
      {"nil", std::monostate{}},
      {"score", 9.5},
      {"tags", rune::MetadataArray{std::string("biology"),
                                    std::string("vision")}},
      {"year", std::int64_t{2025}},
  };
}

TEST(MetadataTest, AcceptsEverySupportedValueType) {
  const rune::Metadata metadata{
      {"null", std::monostate{}},
      {"boolean", true},
      {"integer", std::int64_t{42}},
      {"floating", 4.5},
      {"string", std::string("value")},
      {"array", rune::MetadataArray{std::monostate{}, true,
                                     std::int64_t{7}, 3.5,
                                     std::string("tag")}},
  };

  EXPECT_TRUE(rune::validate_metadata(metadata));
}

TEST(MetadataTest, RejectsInvalidKeysNumbersStringsArraysAndFieldCounts) {
  const rune::Metadata invalid_key{{"", true}};
  const rune::Metadata non_finite{
      {"score", std::numeric_limits<double>::infinity()}};
  const rune::Metadata long_string{
      {"text", std::string(rune::kMaxMetadataStringBytes + 1U, 'x')}};
  const rune::Metadata long_array{
      {"tags", rune::MetadataArray(rune::kMaxMetadataArrayElements + 1U,
                                    std::int64_t{1})}};
  const rune::Metadata invalid_utf8{
      {"text", std::string("\xC3\x28", 2)}};
  rune::Metadata many_fields;
  for (std::size_t index = 0; index < rune::kMaxMetadataFields + 1U; ++index) {
    many_fields.emplace("field-" + std::to_string(index), true);
  }

  const std::array<const rune::Metadata*, 6> invalid{
      &invalid_key, &non_finite, &long_string,
      &long_array, &invalid_utf8, &many_fields};
  for (const auto* metadata : invalid) {
    const auto status = rune::validate_metadata(*metadata);
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, rune::ErrorCode::kInvalidMetadata);
  }
}

TEST(FilterTest, EvaluatesEqualityAndInequalityWithNumericCoercion) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(rune::matches_filter(
      metadata, predicate("year", rune::FilterOperator::kEqual, 2025.0)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("field", rune::FilterOperator::kNotEqual,
                std::string("physics"))));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kEqual,
                std::string("2025"))));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("missing", rune::FilterOperator::kNotEqual,
                std::string("anything"))));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kNotEqual,
                std::string("2025"))));
}

TEST(FilterTest, ComparesLargeIntegersWithoutFloatingPointRounding) {
  const rune::Metadata metadata{
      {"value", std::int64_t{9'007'199'254'740'993}}};

  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("value", rune::FilterOperator::kEqual,
                9'007'199'254'740'992.0)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("value", rune::FilterOperator::kGreaterThan,
                9'007'199'254'740'992.0)));
}

TEST(FilterTest, EvaluatesEveryOrderedComparison) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kGreaterThan,
                std::int64_t{2024})));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kGreaterThanOrEqual, 2025.0)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("score", rune::FilterOperator::kLessThan, 10.0)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("score", rune::FilterOperator::kLessThanOrEqual, 9.5)));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("field", rune::FilterOperator::kGreaterThan,
                std::int64_t{1})));
}

TEST(FilterTest, EvaluatesMembershipWithoutMatchingMissingFields) {
  const auto metadata = sample_metadata();
  const rune::MetadataArray years{std::int64_t{2024}, 2025.0};
  const rune::MetadataArray excluded{std::int64_t{2021}, std::int64_t{2022}};

  EXPECT_TRUE(rune::matches_filter(
      metadata, predicate("year", rune::FilterOperator::kIn, years)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kNotIn, excluded)));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("missing", rune::FilterOperator::kNotIn, excluded)));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kNotIn,
                rune::MetadataArray{std::string("2025")})));
}

TEST(FilterTest, EvaluatesStringAndArrayContains) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("field", rune::FilterOperator::kContains,
                std::string("biology"))));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("tags", rune::FilterOperator::kContains,
                std::string("vision"))));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("tags", rune::FilterOperator::kContains,
                std::string("physics"))));
}

TEST(FilterTest, EvaluatesFieldPresenceAndAbsence) {
  const auto metadata = sample_metadata();

  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("year", rune::FilterOperator::kExists, true)));
  EXPECT_TRUE(rune::matches_filter(
      metadata,
      predicate("missing", rune::FilterOperator::kExists, false)));
  EXPECT_FALSE(rune::matches_filter(
      metadata,
      predicate("missing", rune::FilterOperator::kExists, true)));
}

TEST(FilterTest, EvaluatesNestedLogicalExpressions) {
  const auto metadata = sample_metadata();
  auto filter = rune::FilterExpression::all({
      predicate("active", rune::FilterOperator::kEqual, true),
      rune::FilterExpression::any({
          predicate("year", rune::FilterOperator::kGreaterThanOrEqual,
                    std::int64_t{2025}),
          predicate("featured", rune::FilterOperator::kEqual, true),
      }),
      rune::FilterExpression::negate(
          predicate("field", rune::FilterOperator::kEqual,
                    std::string("physics"))),
  });

  ASSERT_TRUE(rune::validate_filter(filter));
  EXPECT_TRUE(rune::matches_filter(metadata, filter));
}

TEST(FilterTest, RejectsInvalidOperatorValuesAndLogicalShapes) {
  const auto ordered_string =
      predicate("year", rune::FilterOperator::kGreaterThan,
                std::string("2024"));
  const auto scalar_in =
      predicate("year", rune::FilterOperator::kIn, std::int64_t{2025});
  const auto array_contains =
      predicate("tags", rune::FilterOperator::kContains,
                rune::MetadataArray{std::string("vision")});
  const auto non_boolean_exists =
      predicate("year", rune::FilterOperator::kExists, std::int64_t{1});
  const auto empty_and = rune::FilterExpression::all({});

  for (const auto* filter : {&ordered_string, &scalar_in, &array_contains,
                             &non_boolean_exists, &empty_and}) {
    const auto status = rune::validate_filter(*filter);
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, rune::ErrorCode::kInvalidFilter);
  }
}

TEST(FilterTest, EnforcesDepthAndNodeLimits) {
  auto too_deep =
      predicate("year", rune::FilterOperator::kEqual, std::int64_t{2025});
  for (std::size_t depth = 0; depth < rune::kMaxFilterDepth; ++depth) {
    too_deep = rune::FilterExpression::negate(std::move(too_deep));
  }
  std::vector<rune::FilterExpression> children;
  children.reserve(rune::kMaxFilterNodes + 1U);
  for (std::size_t index = 0; index < rune::kMaxFilterNodes + 1U; ++index) {
    children.push_back(
        predicate("year", rune::FilterOperator::kEqual,
                  static_cast<std::int64_t>(index)));
  }
  const auto too_many = rune::FilterExpression::all(std::move(children));

  EXPECT_FALSE(rune::validate_filter(too_deep));
  EXPECT_FALSE(rune::validate_filter(too_many));
}

}  // namespace
