#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "rune/index/index_config.hpp"
#include "rune/index/vector_index.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/vector/distance.hpp"

namespace rune {

inline constexpr std::size_t kMaxCollectionNameBytes = 64;
inline constexpr std::size_t kMaxExternalIdBytes = 512;
inline constexpr std::size_t kMaxVectorDimensions = 65'536;

enum class IndexRecoveryState {
  kNotApplicable,
  kFresh,
  kLoaded,
  kRebuilt,
};

[[nodiscard]] constexpr std::string_view to_string(
    IndexRecoveryState state) noexcept {
  switch (state) {
    case IndexRecoveryState::kNotApplicable:
      return "not_applicable";
    case IndexRecoveryState::kFresh:
      return "fresh";
    case IndexRecoveryState::kLoaded:
      return "loaded";
    case IndexRecoveryState::kRebuilt:
      return "rebuilt";
  }
  return "unknown";
}

struct CollectionConfig {
  std::string name;
  std::size_t dimensions;
  vector::DistanceMetric metric;
  index::IndexConfig index{};

  friend bool operator==(const CollectionConfig&, const CollectionConfig&) =
      default;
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

  [[nodiscard]] Result<InternalId> restore_insert(
      ExternalId external_id, std::span<const float> vector,
      Metadata metadata,
      std::chrono::system_clock::time_point created_at);
  [[nodiscard]] Status restore_remove(std::string_view external_id);
  [[nodiscard]] Status restore_index(
      std::span<const std::byte> snapshot,
      std::uint64_t expected_mutation_sequence);
  [[nodiscard]] Result<std::vector<std::byte>> serialize_index(
      std::uint64_t mutation_sequence) const;
  [[nodiscard]] std::vector<Record> active_records() const;
  [[nodiscard]] Result<Collection> compacted() const;

  [[nodiscard]] Result<std::vector<SearchResult>> search(std::span<const float> query,
                                                          std::size_t top_k,
                                                          const FilterExpression* filter =
                                                              nullptr,
                                                          const index::SearchOptions& options =
                                                              {},
                                                          const SearchProjection& projection =
                                                              {}) const;

  [[nodiscard]] const CollectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] std::size_t active_size() const noexcept { return active_size_; }
  [[nodiscard]] std::size_t allocated_size() const noexcept { return records_.size(); }
  [[nodiscard]] std::size_t tombstone_size() const noexcept {
    return records_.size() - active_size_;
  }
  [[nodiscard]] double tombstone_ratio() const noexcept {
    return records_.empty()
               ? 0.0
               : static_cast<double>(tombstone_size()) /
                     static_cast<double>(records_.size());
  }
  [[nodiscard]] IndexRecoveryState index_recovery_state() const noexcept {
    return index_recovery_state_;
  }

 private:
  Collection(CollectionConfig config,
             std::unique_ptr<index::VectorIndex> index);
  [[nodiscard]] Result<InternalId> insert_impl(
      ExternalId external_id, std::span<const float> vector,
      Metadata metadata,
      std::chrono::system_clock::time_point created_at, bool update_index);
  [[nodiscard]] Status remove_impl(std::string_view external_id,
                                   bool update_index);

  CollectionConfig config_;
  std::unique_ptr<index::VectorIndex> index_;
  std::vector<Record> records_;
  std::unordered_map<ExternalId, InternalId> external_to_internal_;
  std::size_t active_size_{0};
  IndexRecoveryState index_recovery_state_{
      IndexRecoveryState::kNotApplicable};
};

}  // namespace rune
