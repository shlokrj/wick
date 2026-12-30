#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "wick/index/index_config.hpp"
#include "wick/metadata.hpp"
#include "wick/record.hpp"
#include "wick/result.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"

namespace wick::index {

inline constexpr std::size_t kMaxSearchTraceSteps = 8192;

// One distance comparison. `from` is the record whose neighbor list led here;
// it equals `internal_id` when a layer starts from its entry point.
struct SearchTraceStep {
  InternalId internal_id;
  InternalId from;
  std::size_t level;
  double distance;
};

// Filled only by graph indexes. `compared` counts every comparison, including
// any past the step limit.
struct SearchTrace {
  bool recorded{false};
  std::size_t compared{0};
  std::vector<SearchTraceStep> steps;

  void add(const SearchTraceStep& step) {
    ++compared;
    if (steps.size() < kMaxSearchTraceSteps) {
      steps.push_back(step);
    }
  }
};

struct SearchOptions {
  std::optional<std::size_t> ef_search{};
  SearchTrace* trace{nullptr};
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

}  // namespace wick::index
