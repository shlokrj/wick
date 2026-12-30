#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "wick/result.hpp"

namespace wick::index {

inline constexpr std::size_t kMinHnswM = 2;
inline constexpr std::size_t kMaxHnswM = 64;
inline constexpr std::size_t kMaxHnswEf = 4096;
inline constexpr std::size_t kMaxHnswLevel = 32;

enum class IndexType {
  kExact,
  kHnsw,
};

struct HnswConfig {
  std::size_t m{16};
  std::size_t ef_construction{200};
  std::size_t ef_search{64};
  std::uint64_t seed{42};

  friend bool operator==(const HnswConfig&, const HnswConfig&) = default;
};

struct IndexConfig {
  IndexType type{IndexType::kExact};
  HnswConfig hnsw{};

  friend bool operator==(const IndexConfig&, const IndexConfig&) = default;
};

[[nodiscard]] constexpr bool is_valid(IndexType type) noexcept {
  switch (type) {
    case IndexType::kExact:
    case IndexType::kHnsw:
      return true;
  }
  return false;
}

[[nodiscard]] constexpr std::string_view to_string(IndexType type) noexcept {
  switch (type) {
    case IndexType::kExact:
      return "exact";
    case IndexType::kHnsw:
      return "hnsw";
  }
  return "unknown";
}

[[nodiscard]] Status validate_config(const IndexConfig& config);

}  // namespace wick::index
