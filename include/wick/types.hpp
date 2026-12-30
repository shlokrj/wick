#pragma once

#include <compare>
#include <cstdint>
#include <string>

namespace wick {

using ExternalId = std::string;

struct InternalId {
  std::uint64_t value;

  friend auto operator<=>(const InternalId&, const InternalId&) = default;
};

}  // namespace wick
