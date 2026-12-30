#pragma once

#include <chrono>
#include <optional>
#include <vector>

#include "wick/metadata.hpp"
#include "wick/types.hpp"

namespace wick {

struct Record {
  InternalId internal_id;
  ExternalId external_id;
  std::vector<float> vector;
  Metadata metadata;
  std::chrono::system_clock::time_point created_at;
  bool deleted{false};
};

struct SearchProjection {
  bool include_vector{false};
  bool include_metadata{false};
};

struct SearchResult {
  InternalId internal_id;
  ExternalId external_id;
  double distance;
  std::optional<std::vector<float>> vector;
  std::optional<Metadata> metadata;
};

}  // namespace wick
