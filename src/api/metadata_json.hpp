#pragma once

#include <nlohmann/json_fwd.hpp>

#include "rune/metadata.hpp"
#include "rune/result.hpp"

namespace rune::api {

[[nodiscard]] Result<Metadata> parse_metadata_json(
    const nlohmann::json& value);
[[nodiscard]] Result<FilterExpression> parse_filter_json(
    const nlohmann::json& value);
[[nodiscard]] nlohmann::json metadata_json(const Metadata& metadata);

}  // namespace rune::api
