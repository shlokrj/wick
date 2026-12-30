#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/metadata.hpp"
#include "wick/record.hpp"
#include "wick/result.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"

namespace wick::index {

inline constexpr std::uint16_t kHnswSnapshotFormatVersion = 1;
inline constexpr std::size_t kHnswSnapshotHeaderBytes = 72;
inline constexpr std::size_t kMaxHnswSnapshotBytes = 1U << 30U;

class HnswIndex final : public VectorIndex {
 public:
  HnswIndex(HnswConfig config, vector::DistanceMetric metric);

  [[nodiscard]] Status insert(
      InternalId id, std::span<const Record> records) override;
  [[nodiscard]] Status remove(InternalId id) override;
  [[nodiscard]] Result<std::vector<IndexCandidate>> search(
      std::span<const float> query, std::size_t top_k,
      std::span<const Record> records, const FilterExpression* filter,
      const SearchOptions& options) const override;
  [[nodiscard]] Result<std::vector<std::byte>> serialize(
      std::uint64_t mutation_sequence) const override;

  [[nodiscard]] static Result<std::unique_ptr<HnswIndex>> restore(
      std::span<const std::byte> snapshot, const HnswConfig& config,
      vector::DistanceMetric metric, std::span<const Record> records,
      std::uint64_t expected_mutation_sequence);

  [[nodiscard]] std::size_t size() const noexcept override {
    return nodes_.size();
  }
  [[nodiscard]] IndexType type() const noexcept override {
    return IndexType::kHnsw;
  }

  [[nodiscard]] std::optional<InternalId> entry_point() const noexcept {
    return entry_point_;
  }
  [[nodiscard]] std::size_t max_level() const noexcept { return max_level_; }
  [[nodiscard]] std::optional<std::size_t> node_level(
      InternalId id) const noexcept;
  [[nodiscard]] std::span<const InternalId> neighbors(
      InternalId id, std::size_t level) const noexcept;
  [[nodiscard]] bool is_deleted(InternalId id) const noexcept;

 private:
  struct Node {
    std::size_t level;
    std::vector<std::vector<InternalId>> neighbors;
    bool deleted{false};
  };

  [[nodiscard]] std::size_t random_level();
  [[nodiscard]] IndexCandidate greedy_search(
      std::span<const float> query, InternalId entry, std::size_t level,
      std::span<const Record> records, SearchTrace* trace = nullptr) const;
  [[nodiscard]] std::vector<IndexCandidate> search_layer(
      std::span<const float> query, InternalId entry, std::size_t ef,
      std::size_t level, std::span<const Record> records,
      SearchTrace* trace = nullptr) const;
  [[nodiscard]] std::vector<InternalId> select_neighbors(
      std::span<const IndexCandidate> candidates, std::size_t limit,
      std::span<const Record> records) const;
  void connect(InternalId left, InternalId right, std::size_t level,
               std::span<const Record> records);
  void prune(InternalId id, std::size_t level,
             std::span<const Record> records);
  [[nodiscard]] double distance(
      std::span<const float> query, InternalId id,
      std::span<const Record> records) const noexcept;

  HnswConfig config_;
  vector::DistanceMetric metric_;
  std::mt19937_64 random_;
  std::vector<Node> nodes_;
  std::optional<InternalId> entry_point_;
  std::size_t max_level_{0};
  std::size_t active_size_{0};
};

}  // namespace wick::index
