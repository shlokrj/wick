#include "wick/index/hnsw_index.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <queue>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/metadata.hpp"
#include "wick/record.hpp"
#include "wick/result.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"

namespace wick::index {
namespace {

struct NearestFirst {
  bool operator()(const IndexCandidate& left,
                  const IndexCandidate& right) const noexcept {
    return is_better(right, left);
  }
};

struct FarthestFirst {
  bool operator()(const IndexCandidate& left,
                  const IndexCandidate& right) const noexcept {
    return is_better(left, right);
  }
};

std::size_t record_index(InternalId id) noexcept {
  return static_cast<std::size_t>(id.value);
}

bool contains_id(std::span<const InternalId> ids, InternalId id) {
  return std::ranges::find(ids, id) != ids.end();
}

}  // namespace

HnswIndex::HnswIndex(HnswConfig config, vector::DistanceMetric metric)
    : config_(config), metric_(metric), random_(config.seed) {}

std::size_t HnswIndex::random_level() {
  std::size_t level = 0;
  while (level < kMaxHnswLevel &&
         random_() % static_cast<std::uint64_t>(config_.m) == 0U) {
    ++level;
  }
  return level;
}

double HnswIndex::distance(std::span<const float> query, InternalId id,
                           std::span<const Record> records) const noexcept {
  const auto index = record_index(id);
  assert(index < records.size());
  return vector::distance_unchecked(query, records[index].vector, metric_);
}

IndexCandidate HnswIndex::greedy_search(
    std::span<const float> query, InternalId entry, std::size_t level,
    std::span<const Record> records, SearchTrace* trace) const {
  IndexCandidate current{
      .internal_id = entry,
      .distance = distance(query, entry, records),
  };
  if (trace != nullptr) {
    trace->add({.internal_id = entry,
                .from = entry,
                .level = level,
                .distance = current.distance});
  }

  bool improved = true;
  while (improved) {
    improved = false;
    const InternalId expanded = current.internal_id;
    const auto index = record_index(expanded);
    assert(index < nodes_.size());
    if (nodes_[index].neighbors.size() <= level) {
      break;
    }
    for (const InternalId neighbor : nodes_[index].neighbors[level]) {
      IndexCandidate candidate{
          .internal_id = neighbor,
          .distance = distance(query, neighbor, records),
      };
      if (trace != nullptr) {
        trace->add({.internal_id = neighbor,
                    .from = expanded,
                    .level = level,
                    .distance = candidate.distance});
      }
      if (is_better(candidate, current)) {
        current = candidate;
        improved = true;
      }
    }
  }
  return current;
}

std::vector<IndexCandidate> HnswIndex::search_layer(
    std::span<const float> query, InternalId entry, std::size_t ef,
    std::size_t level, std::span<const Record> records,
    SearchTrace* trace) const {
  if (nodes_.empty() || ef == 0) {
    return {};
  }

  std::unordered_set<std::uint64_t> visited;
  visited.reserve(std::min(nodes_.size(), std::max<std::size_t>(ef * 2U, 16U)));
  std::priority_queue<IndexCandidate, std::vector<IndexCandidate>,
                      NearestFirst>
      candidates;
  std::priority_queue<IndexCandidate, std::vector<IndexCandidate>,
                      FarthestFirst>
      nearest;

  const IndexCandidate initial{
      .internal_id = entry,
      .distance = distance(query, entry, records),
  };
  if (trace != nullptr) {
    trace->add({.internal_id = entry,
                .from = entry,
                .level = level,
                .distance = initial.distance});
  }
  candidates.push(initial);
  nearest.push(initial);
  visited.insert(entry.value);

  while (!candidates.empty()) {
    const auto current = candidates.top();
    if (nearest.size() >= ef && is_better(nearest.top(), current)) {
      break;
    }
    candidates.pop();

    const auto current_index = record_index(current.internal_id);
    assert(current_index < nodes_.size());
    if (nodes_[current_index].neighbors.size() <= level) {
      continue;
    }
    for (const InternalId neighbor : nodes_[current_index].neighbors[level]) {
      assert(record_index(neighbor) < nodes_.size());
      if (!visited.insert(neighbor.value).second) {
        continue;
      }

      IndexCandidate candidate{
          .internal_id = neighbor,
          .distance = distance(query, neighbor, records),
      };
      if (trace != nullptr) {
        trace->add({.internal_id = neighbor,
                    .from = current.internal_id,
                    .level = level,
                    .distance = candidate.distance});
      }
      if (nearest.size() < ef || is_better(candidate, nearest.top())) {
        candidates.push(candidate);
        nearest.push(candidate);
        if (nearest.size() > ef) {
          nearest.pop();
        }
      }
    }
  }

  std::vector<IndexCandidate> results;
  results.reserve(nearest.size());
  while (!nearest.empty()) {
    results.push_back(nearest.top());
    nearest.pop();
  }
  std::ranges::sort(results, is_better);
  return results;
}

std::vector<InternalId> HnswIndex::select_neighbors(
    std::span<const IndexCandidate> candidates, std::size_t limit,
    std::span<const Record> records) const {
  std::vector<IndexCandidate> ordered(candidates.begin(), candidates.end());
  std::ranges::sort(ordered, is_better);

  std::vector<InternalId> selected;
  std::vector<InternalId> rejected;
  selected.reserve(std::min(limit, ordered.size()));
  rejected.reserve(ordered.size());

  for (const auto& candidate : ordered) {
    const auto candidate_index = record_index(candidate.internal_id);
    assert(candidate_index < nodes_.size());
    if (nodes_[candidate_index].deleted ||
        contains_id(selected, candidate.internal_id) ||
        contains_id(rejected, candidate.internal_id)) {
      continue;
    }

    bool diverse = true;
    for (const InternalId neighbor : selected) {
      const auto neighbor_index = record_index(neighbor);
      const double neighbor_distance = vector::distance_unchecked(
          records[candidate_index].vector, records[neighbor_index].vector,
          metric_);
      if (neighbor_distance < candidate.distance) {
        diverse = false;
        break;
      }
    }
    if (diverse && selected.size() < limit) {
      selected.push_back(candidate.internal_id);
    } else {
      rejected.push_back(candidate.internal_id);
    }
  }

  for (const InternalId candidate : rejected) {
    if (selected.size() >= limit) {
      break;
    }
    selected.push_back(candidate);
  }
  return selected;
}

void HnswIndex::prune(InternalId id, std::size_t level,
                      std::span<const Record> records) {
  const auto index = record_index(id);
  assert(index < nodes_.size());
  if (nodes_[index].neighbors.size() <= level) {
    return;
  }

  auto& neighbors = nodes_[index].neighbors[level];
  const std::size_t limit = level == 0 ? config_.m * 2U : config_.m;
  if (neighbors.size() <= limit) {
    return;
  }

  std::vector<IndexCandidate> candidates;
  candidates.reserve(neighbors.size());
  for (const InternalId neighbor : neighbors) {
    if (neighbor == id) {
      continue;
    }
    candidates.push_back({
        .internal_id = neighbor,
        .distance =
            distance(records[index].vector, neighbor, records),
    });
  }
  neighbors = select_neighbors(candidates, limit, records);
}

void HnswIndex::connect(InternalId left, InternalId right,
                        std::size_t level,
                        std::span<const Record> records) {
  const auto left_index = record_index(left);
  const auto right_index = record_index(right);
  assert(left_index < nodes_.size());
  assert(right_index < nodes_.size());
  assert(nodes_[left_index].neighbors.size() > level);
  assert(nodes_[right_index].neighbors.size() > level);

  auto& left_neighbors = nodes_[left_index].neighbors[level];
  if (!contains_id(left_neighbors, right)) {
    left_neighbors.push_back(right);
  }
  auto& right_neighbors = nodes_[right_index].neighbors[level];
  if (!contains_id(right_neighbors, left)) {
    right_neighbors.push_back(left);
  }
  prune(left, level, records);
  prune(right, level, records);
}

Status HnswIndex::insert(InternalId id,
                         std::span<const Record> records) {
  if (id.value != nodes_.size() || records.size() != nodes_.size() + 1U) {
    return Status::failure(
        {ErrorCode::kInternalError,
         "HNSW insert is not aligned with record storage"});
  }

  const std::size_t level = random_level();
  nodes_.push_back({
      .level = level,
      .neighbors = std::vector<std::vector<InternalId>>(level + 1U),
  });

  if (!entry_point_.has_value() || active_size_ == 0) {
    entry_point_ = id;
    max_level_ = level;
    ++active_size_;
    return Status::success();
  }

  InternalId current = *entry_point_;
  for (std::size_t search_level = max_level_;
       search_level > level; --search_level) {
    current =
        greedy_search(records.back().vector, current, search_level, records)
            .internal_id;
  }

  const std::size_t first_layer = std::min(level, max_level_);
  for (std::size_t layer = first_layer + 1U; layer-- > 0U;) {
    const auto candidates =
        search_layer(records.back().vector, current, config_.ef_construction,
                     layer, records);
    const std::size_t neighbor_limit =
        layer == 0 ? config_.m * 2U : config_.m;
    const auto selected =
        select_neighbors(candidates, neighbor_limit, records);
    for (const InternalId neighbor : selected) {
      connect(id, neighbor, layer, records);
    }
    if (!candidates.empty()) {
      current = candidates.front().internal_id;
    }
  }

  if (level > max_level_) {
    entry_point_ = id;
    max_level_ = level;
  }
  ++active_size_;
  return Status::success();
}

Status HnswIndex::remove(InternalId id) {
  const auto index = record_index(id);
  if (index >= nodes_.size() || nodes_[index].deleted) {
    return Status::failure(
        {ErrorCode::kInternalError,
         "HNSW delete references an unknown active internal ID"});
  }
  nodes_[index].deleted = true;
  assert(active_size_ > 0);
  --active_size_;
  return Status::success();
}

Result<std::vector<IndexCandidate>> HnswIndex::search(
    std::span<const float> query, std::size_t top_k,
    std::span<const Record> records, const FilterExpression* filter,
    const SearchOptions& options) const {
  if (options.ef_search.has_value() &&
      (*options.ef_search == 0 || *options.ef_search > kMaxHnswEf)) {
    return Result<std::vector<IndexCandidate>>::failure(
        {ErrorCode::kInvalidArgument,
         "ef_search must be between 1 and " +
             std::to_string(kMaxHnswEf)});
  }
  if (nodes_.empty() || active_size_ == 0) {
    return Result<std::vector<IndexCandidate>>::success({});
  }
  if (records.size() != nodes_.size()) {
    return Result<std::vector<IndexCandidate>>::failure(
        {ErrorCode::kInternalError,
         "HNSW graph is not aligned with record storage"});
  }

  if (options.trace != nullptr) {
    *options.trace = SearchTrace{};
    options.trace->recorded = true;
  }

  InternalId current = *entry_point_;
  for (std::size_t level = max_level_; level > 0; --level) {
    current = greedy_search(query, current, level, records, options.trace)
                  .internal_id;
  }

  const std::size_t configured_ef =
      options.ef_search.value_or(config_.ef_search);
  std::size_t breadth =
      std::min(nodes_.size(), std::max(top_k, configured_ef));
  while (true) {
    const auto candidates =
        search_layer(query, current, breadth, 0, records, options.trace);
    std::vector<IndexCandidate> results;
    results.reserve(std::min(top_k, candidates.size()));
    for (const auto& candidate : candidates) {
      const auto index = record_index(candidate.internal_id);
      const Record& record = records[index];
      if (nodes_[index].deleted || record.deleted ||
          (filter != nullptr &&
           !matches_filter(record.metadata, *filter))) {
        continue;
      }
      results.push_back(candidate);
      if (results.size() == top_k) {
        break;
      }
    }

    if (results.size() == top_k || breadth == nodes_.size()) {
      return Result<std::vector<IndexCandidate>>::success(
          std::move(results));
    }
    const std::size_t doubled =
        breadth > std::numeric_limits<std::size_t>::max() / 2U
            ? nodes_.size()
            : breadth * 2U;
    breadth =
        std::min(nodes_.size(), std::max(breadth + 1U, doubled));
  }
}

std::optional<std::size_t> HnswIndex::node_level(
    InternalId id) const noexcept {
  const auto index = record_index(id);
  if (index >= nodes_.size()) {
    return std::nullopt;
  }
  return nodes_[index].level;
}

std::span<const InternalId> HnswIndex::neighbors(
    InternalId id, std::size_t level) const noexcept {
  const auto index = record_index(id);
  if (index >= nodes_.size() || nodes_[index].neighbors.size() <= level) {
    return {};
  }
  return nodes_[index].neighbors[level];
}

bool HnswIndex::is_deleted(InternalId id) const noexcept {
  const auto index = record_index(id);
  return index < nodes_.size() && nodes_[index].deleted;
}

}  // namespace wick::index
