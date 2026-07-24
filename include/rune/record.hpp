#pragma once

#include <chrono>
#include <vector>

#include "rune/metadata.hpp"
#include "rune/types.hpp"

namespace rune {

struct Record {
  InternalId internal_id;
  ExternalId external_id;
  std::vector<float> vector;
  Metadata metadata;
  std::chrono::system_clock::time_point created_at;
  bool deleted{false};
};

struct SearchResult {
  InternalId internal_id;
  ExternalId external_id;
  double distance;
};

}  // namespace rune
