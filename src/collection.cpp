#include "rune/collection.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rune/error.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"
#include "rune/vector/distance.hpp"
#include "rune/vector/validation.hpp"

namespace rune {
namespace {

Status validate_collection_config(const CollectionConfig& config) {
  if (config.name.empty() || config.name.size() > kMaxCollectionNameBytes) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "collection name must contain between 1 and " +
             std::to_string(kMaxCollectionNameBytes) + " bytes"});
  }

  const auto valid_name_character = [](char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9') || character == '_' || character == '-';
  };
  if (!std::ranges::all_of(config.name, valid_name_character)) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "collection name may contain only lowercase letters, numbers, underscores, and hyphens"});
  }

  if (config.dimensions == 0 || config.dimensions > kMaxVectorDimensions) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "collection dimensions must be between 1 and " +
             std::to_string(kMaxVectorDimensions)});
  }

  if (!vector::is_valid(config.metric)) {
    return Status::failure(
        {ErrorCode::kInvalidArgument, "collection distance metric is invalid"});
  }

  return Status::success();
}

Status validate_external_id(std::string_view external_id) {
  if (external_id.empty() || external_id.size() > kMaxExternalIdBytes) {
    return Status::failure(
        {ErrorCode::kInvalidArgument,
         "record ID must contain between 1 and " + std::to_string(kMaxExternalIdBytes) + " bytes"});
  }

  const auto is_control_character = [](char character) {
    const auto byte = static_cast<unsigned char>(character);
    return byte < 0x20U || byte == 0x7FU;
  };
  if (std::ranges::any_of(external_id, is_control_character)) {
    return Status::failure(
        {ErrorCode::kInvalidArgument, "record ID must not contain control characters"});
  }

  return Status::success();
}

Error record_not_found(std::string_view external_id) {
  return {ErrorCode::kRecordNotFound, "record '" + std::string(external_id) + "' was not found"};
}

bool is_better(const SearchResult& left, const SearchResult& right) noexcept {
  if (left.distance != right.distance) {
    return left.distance < right.distance;
  }
  return left.internal_id < right.internal_id;
}

struct BetterResult {
  bool operator()(const SearchResult& left, const SearchResult& right) const noexcept {
    return is_better(left, right);
  }
};

}  // namespace

Result<Collection> Collection::create(CollectionConfig config) {
  const auto status = validate_collection_config(config);
  if (!status) {
    return Result<Collection>::failure(status.error());
  }

  return Result<Collection>::success(Collection(std::move(config)));
}

Collection::Collection(CollectionConfig config) : config_(std::move(config)) {}

Status Collection::validate_insert(std::string_view external_id,
                                   std::span<const float> vector,
                                   const Metadata& metadata) const {
  const auto id_status = validate_external_id(external_id);
  if (!id_status) {
    return id_status;
  }

  if (external_to_internal_.contains(std::string(external_id))) {
    return Status::failure(
        {ErrorCode::kDuplicateId,
         "record ID '" + std::string(external_id) + "' already exists"});
  }

  const auto vector_status =
      vector::validate_vector(vector, config_.dimensions, config_.metric);
  if (!vector_status) {
    return vector_status;
  }

  const auto metadata_status = validate_metadata(metadata);
  if (!metadata_status) {
    return metadata_status;
  }

  return Status::success();
}

Result<InternalId> Collection::insert(
    ExternalId external_id, std::span<const float> vector,
    Metadata metadata,
    std::chrono::system_clock::time_point created_at) {
  const auto validation = validate_insert(external_id, vector, metadata);
  if (!validation) {
    return Result<InternalId>::failure(validation.error());
  }

  const InternalId internal_id{static_cast<std::uint64_t>(records_.size())};
  Record record{
      .internal_id = internal_id,
      .external_id = std::move(external_id),
      .vector = std::vector<float>(vector.begin(), vector.end()),
      .metadata = std::move(metadata),
      .created_at = created_at,
  };

  records_.push_back(std::move(record));
  try {
    const auto [unused, inserted] =
        external_to_internal_.emplace(records_.back().external_id, internal_id);
    static_cast<void>(unused);
    if (!inserted) {
      records_.pop_back();
      return Result<InternalId>::failure(
          {ErrorCode::kDuplicateId, "record ID already exists"});
    }
  } catch (...) {
    records_.pop_back();
    throw;
  }

  ++active_size_;
  return Result<InternalId>::success(internal_id);
}

Result<Record> Collection::get(std::string_view external_id) const {
  const auto iterator = external_to_internal_.find(std::string(external_id));
  if (iterator == external_to_internal_.end()) {
    return Result<Record>::failure(record_not_found(external_id));
  }

  const auto index = static_cast<std::size_t>(iterator->second.value);
  assert(index < records_.size());
  const Record& record = records_[index];
  if (record.deleted) {
    return Result<Record>::failure(record_not_found(external_id));
  }

  return Result<Record>::success(record);
}

Status Collection::remove(std::string_view external_id) {
  const auto iterator = external_to_internal_.find(std::string(external_id));
  if (iterator == external_to_internal_.end()) {
    return Status::failure(record_not_found(external_id));
  }

  const auto index = static_cast<std::size_t>(iterator->second.value);
  assert(index < records_.size());
  Record& record = records_[index];
  if (record.deleted) {
    return Status::failure(record_not_found(external_id));
  }

  record.deleted = true;
  assert(active_size_ > 0);
  --active_size_;
  return Status::success();
}

Result<std::vector<SearchResult>> Collection::search(std::span<const float> query,
                                                     std::size_t top_k,
                                                     const FilterExpression* filter) const {
  if (top_k == 0) {
    return Result<std::vector<SearchResult>>::failure(
        {ErrorCode::kInvalidTopK, "top_k must be greater than zero"});
  }

  const auto query_status =
      vector::validate_vector(query, config_.dimensions, config_.metric);
  if (!query_status) {
    return Result<std::vector<SearchResult>>::failure(query_status.error());
  }
  if (filter != nullptr) {
    const auto filter_status = validate_filter(*filter);
    if (!filter_status) {
      return Result<std::vector<SearchResult>>::failure(filter_status.error());
    }
  }

  std::priority_queue<SearchResult, std::vector<SearchResult>, BetterResult> best_results;
  for (const Record& record : records_) {
    if (record.deleted ||
        (filter != nullptr && !matches_filter(record.metadata, *filter))) {
      continue;
    }

    SearchResult candidate{
        .internal_id = record.internal_id,
        .external_id = record.external_id,
        .distance = vector::distance_unchecked(query, record.vector, config_.metric),
    };

    if (best_results.size() < top_k) {
      best_results.push(std::move(candidate));
    } else if (is_better(candidate, best_results.top())) {
      best_results.pop();
      best_results.push(std::move(candidate));
    }
  }

  std::vector<SearchResult> results;
  results.reserve(best_results.size());
  while (!best_results.empty()) {
    results.push_back(best_results.top());
    best_results.pop();
  }
  std::ranges::sort(results, is_better);

  return Result<std::vector<SearchResult>>::success(std::move(results));
}

}  // namespace rune
