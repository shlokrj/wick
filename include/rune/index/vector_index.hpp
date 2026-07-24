#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "rune/index/index_config.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"
#include "rune/vector/distance.hpp"

namespace rune::index {

struct SearchOptions {
  std::optional<std::size_t> ef_search;
};

struct IndexCandidate {
  InternalId internal_id;
  double distance;
};

[[nodiscard]] bool is_better(const IndexCandidate& left,
                             const IndexCandidate& right) noexcept;

class VectorIndex {
 public:
  VectorIndex() = default;
  VectorIndex(const VectorIndex&) = delete;
  VectorIndex& operator=(const VectorIndex&) = delete;
  VectorIndex(VectorIndex&&) = delete;
  VectorIndex& operator=(VectorIndex&&) = delete;
  virtual ~VectorIndex() = default;

  [[nodiscard]] virtual Status insert(
      InternalId id, std::span<const Record> records) = 0;
  [[nodiscard]] virtual Status remove(InternalId id) = 0;
  [[nodiscard]] virtual Result<std::vector<IndexCandidate>> search(
      std::span<const float> query, std::size_t top_k,
      std::span<const Record> records, const FilterExpression* filter,
      const SearchOptions& options) const = 0;
  [[nodiscard]] virtual Result<std::vector<std::byte>> serialize(
      std::uint64_t mutation_sequence) const = 0;
  [[nodiscard]] virtual std::size_t size() const noexcept = 0;
  [[nodiscard]] virtual IndexType type() const noexcept = 0;
};

[[nodiscard]] Result<std::unique_ptr<VectorIndex>> create_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric);
[[nodiscard]] Result<std::unique_ptr<VectorIndex>> rebuild_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric,
    std::span<const Record> records);
[[nodiscard]] Result<std::unique_ptr<VectorIndex>> restore_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric,
    std::span<const Record> records, std::span<const std::byte> snapshot,
    std::uint64_t expected_mutation_sequence);

}  // namespace rune::index
