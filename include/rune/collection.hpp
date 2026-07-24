#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "rune/record.hpp"
#include "rune/metadata.hpp"
#include "rune/result.hpp"
#include "rune/vector/distance.hpp"

namespace rune {

inline constexpr std::size_t kMaxCollectionNameBytes = 64;
inline constexpr std::size_t kMaxExternalIdBytes = 512;
inline constexpr std::size_t kMaxVectorDimensions = 65'536;

struct CollectionConfig {
  std::string name;
  std::size_t dimensions;
  vector::DistanceMetric metric;
};

class Collection {
 public:
  [[nodiscard]] static Result<Collection> create(CollectionConfig config);

  Collection(const Collection&) = delete;
  Collection& operator=(const Collection&) = delete;
  Collection(Collection&&) noexcept = default;
  Collection& operator=(Collection&&) noexcept = default;
  ~Collection() = default;

  [[nodiscard]] Status validate_insert(std::string_view external_id,
                                       std::span<const float> vector,
                                       const Metadata& metadata = {}) const;
  [[nodiscard]] Result<InternalId> insert(
      ExternalId external_id, std::span<const float> vector,
      Metadata metadata = {},
      std::chrono::system_clock::time_point created_at =
          std::chrono::system_clock::now());
  [[nodiscard]] Result<Record> get(std::string_view external_id) const;
  [[nodiscard]] Status remove(std::string_view external_id);

  [[nodiscard]] Result<std::vector<SearchResult>> search(std::span<const float> query,
                                                          std::size_t top_k,
                                                          const FilterExpression* filter =
                                                              nullptr) const;

  [[nodiscard]] const CollectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] std::size_t active_size() const noexcept { return active_size_; }
  [[nodiscard]] std::size_t allocated_size() const noexcept { return records_.size(); }

 private:
  explicit Collection(CollectionConfig config);

  CollectionConfig config_;
  std::vector<Record> records_;
  std::unordered_map<ExternalId, InternalId> external_to_internal_;
  std::size_t active_size_{0};
};

}  // namespace rune
