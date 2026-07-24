#include "rune/index/vector_index.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <queue>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "rune/error.hpp"
#include "rune/index/hnsw_index.hpp"
#include "rune/index/index_config.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"
#include "rune/vector/distance.hpp"

namespace rune::index {
namespace {

struct BetterCandidate {
  bool operator()(const IndexCandidate& left,
                  const IndexCandidate& right) const noexcept {
    return is_better(left, right);
  }
};

class ExactIndex final : public VectorIndex {
 public:
  explicit ExactIndex(vector::DistanceMetric metric) : metric_(metric) {}

  [[nodiscard]] Status insert(
      InternalId id, std::span<const Record> records) override {
    if (id.value != size_ || records.size() != size_ + 1U) {
      return Status::failure(
          {ErrorCode::kInternalError,
           "exact index insert is not aligned with record storage"});
    }
    ++size_;
    return Status::success();
  }

  [[nodiscard]] Status remove(InternalId id) override {
    if (id.value >= size_) {
      return Status::failure(
          {ErrorCode::kInternalError,
           "exact index delete references an unknown internal ID"});
    }
    return Status::success();
  }

  [[nodiscard]] Result<std::vector<IndexCandidate>> search(
      std::span<const float> query, std::size_t top_k,
      std::span<const Record> records, const FilterExpression* filter,
      const SearchOptions& options) const override {
    if (options.ef_search.has_value()) {
      return Result<std::vector<IndexCandidate>>::failure(
          {ErrorCode::kInvalidArgument,
           "ef_search is available only for HNSW collections"});
    }

    std::priority_queue<IndexCandidate, std::vector<IndexCandidate>,
                        BetterCandidate>
        best;
    for (const Record& record : records) {
      if (record.deleted ||
          (filter != nullptr && !matches_filter(record.metadata, *filter))) {
        continue;
      }

      IndexCandidate candidate{
          .internal_id = record.internal_id,
          .distance =
              vector::distance_unchecked(query, record.vector, metric_),
      };
      if (best.size() < top_k) {
        best.push(std::move(candidate));
      } else if (is_better(candidate, best.top())) {
        best.pop();
        best.push(std::move(candidate));
      }
    }

    std::vector<IndexCandidate> results;
    results.reserve(best.size());
    while (!best.empty()) {
      results.push_back(best.top());
      best.pop();
    }
    std::ranges::sort(results, is_better);
    return Result<std::vector<IndexCandidate>>::success(std::move(results));
  }

  [[nodiscard]] std::size_t size() const noexcept override { return size_; }
  [[nodiscard]] IndexType type() const noexcept override {
    return IndexType::kExact;
  }

  [[nodiscard]] Result<std::vector<std::byte>> serialize(
      std::uint64_t mutation_sequence) const override {
    static_cast<void>(mutation_sequence);
    return Result<std::vector<std::byte>>::success({});
  }

 private:
  vector::DistanceMetric metric_;
  std::size_t size_{0};
};

}  // namespace

Status validate_config(const IndexConfig& config) {
  if (!is_valid(config.type)) {
    return Status::failure(
        {ErrorCode::kInvalidArgument, "collection index type is invalid"});
  }
  if (config.type == IndexType::kExact) {
    return Status::success();
  }
  if (config.hnsw.m < kMinHnswM || config.hnsw.m > kMaxHnswM) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "HNSW m must be between " + std::to_string(kMinHnswM) + " and " +
             std::to_string(kMaxHnswM)});
  }
  if (config.hnsw.ef_construction < config.hnsw.m ||
      config.hnsw.ef_construction > kMaxHnswEf) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "HNSW ef_construction must be between m and " +
             std::to_string(kMaxHnswEf)});
  }
  if (config.hnsw.ef_search == 0 ||
      config.hnsw.ef_search > kMaxHnswEf) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "HNSW ef_search must be between 1 and " +
             std::to_string(kMaxHnswEf)});
  }
  return Status::success();
}

bool is_better(const IndexCandidate& left,
               const IndexCandidate& right) noexcept {
  if (left.distance != right.distance) {
    return left.distance < right.distance;
  }
  return left.internal_id < right.internal_id;
}

Result<std::unique_ptr<VectorIndex>> create_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric) {
  const auto status = validate_config(config);
  if (!status) {
    return Result<std::unique_ptr<VectorIndex>>::failure(status.error());
  }
  if (config.type == IndexType::kExact) {
    return Result<std::unique_ptr<VectorIndex>>::success(
        std::make_unique<ExactIndex>(metric));
  }
  return Result<std::unique_ptr<VectorIndex>>::success(
      std::make_unique<HnswIndex>(config.hnsw, metric));
}

Result<std::unique_ptr<VectorIndex>> rebuild_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric,
    std::span<const Record> records) {
  auto rebuilt = create_vector_index(config, metric);
  if (!rebuilt) {
    return rebuilt;
  }
  for (const Record& record : records) {
    const auto inserted = rebuilt.value()->insert(record.internal_id, records.first(
        static_cast<std::size_t>(record.internal_id.value) + 1U));
    if (!inserted) {
      return Result<std::unique_ptr<VectorIndex>>::failure(inserted.error());
    }
    if (record.deleted) {
      const auto removed = rebuilt.value()->remove(record.internal_id);
      if (!removed) {
        return Result<std::unique_ptr<VectorIndex>>::failure(removed.error());
      }
    }
  }
  return rebuilt;
}

Result<std::unique_ptr<VectorIndex>> restore_vector_index(
    const IndexConfig& config, vector::DistanceMetric metric,
    std::span<const Record> records, std::span<const std::byte> snapshot,
    std::uint64_t expected_mutation_sequence) {
  if (config.type != IndexType::kHnsw) {
    return rebuild_vector_index(config, metric, records);
  }
  auto restored = HnswIndex::restore(snapshot, config.hnsw, metric, records,
                                     expected_mutation_sequence);
  if (!restored) {
    return Result<std::unique_ptr<VectorIndex>>::failure(restored.error());
  }
  std::unique_ptr<VectorIndex> index = std::move(restored).value();
  return Result<std::unique_ptr<VectorIndex>>::success(std::move(index));
}

}  // namespace rune::index
