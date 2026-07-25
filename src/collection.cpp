#include "rune/collection.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rune/error.hpp"
#include "rune/index/index_config.hpp"
#include "rune/index/vector_index.hpp"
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

  const auto index_status = index::validate_config(config.index);
  if (!index_status) {
    return index_status;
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

}  // namespace

Result<Collection> Collection::create(CollectionConfig config) {
  const auto status = validate_collection_config(config);
  if (!status) {
    return Result<Collection>::failure(status.error());
  }

  auto index = index::create_vector_index(config.index, config.metric);
  if (!index) {
    return Result<Collection>::failure(index.error());
  }
  return Result<Collection>::success(
      Collection(std::move(config), std::move(index).value()));
}

Collection::Collection(CollectionConfig config,
                       std::unique_ptr<index::VectorIndex> index)
    : config_(std::move(config)),
      index_(std::move(index)),
      index_recovery_state_(
          config_.index.type == index::IndexType::kHnsw
              ? IndexRecoveryState::kFresh
              : IndexRecoveryState::kNotApplicable) {}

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
  return insert_impl(std::move(external_id), vector, std::move(metadata),
                     created_at, true);
}

Result<InternalId> Collection::restore_insert(
    ExternalId external_id, std::span<const float> vector, Metadata metadata,
    std::chrono::system_clock::time_point created_at) {
  return insert_impl(std::move(external_id), vector, std::move(metadata),
                     created_at, false);
}

Result<InternalId> Collection::insert_impl(
    ExternalId external_id, std::span<const float> vector, Metadata metadata,
    std::chrono::system_clock::time_point created_at, bool update_index) {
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

  if (update_index) {
    const auto index_status = index_->insert(internal_id, records_);
    if (!index_status) {
      external_to_internal_.erase(records_.back().external_id);
      records_.pop_back();
      return Result<InternalId>::failure(index_status.error());
    }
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
  return remove_impl(external_id, true);
}

Status Collection::restore_remove(std::string_view external_id) {
  return remove_impl(external_id, false);
}

Status Collection::remove_impl(std::string_view external_id,
                               bool update_index) {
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

  if (update_index) {
    const auto index_status = index_->remove(record.internal_id);
    if (!index_status) {
      return index_status;
    }
  }
  record.deleted = true;
  assert(active_size_ > 0);
  --active_size_;
  return Status::success();
}

Status Collection::restore_index(
    std::span<const std::byte> snapshot,
    std::uint64_t expected_mutation_sequence) {
  if (config_.index.type != index::IndexType::kHnsw) {
    auto rebuilt =
        index::rebuild_vector_index(config_.index, config_.metric, records_);
    if (!rebuilt) {
      return Status::failure(rebuilt.error());
    }
    index_ = std::move(rebuilt).value();
    index_recovery_state_ = IndexRecoveryState::kNotApplicable;
    return Status::success();
  }

  if (!snapshot.empty()) {
    auto restored = index::restore_vector_index(
        config_.index, config_.metric, records_, snapshot,
        expected_mutation_sequence);
    if (restored) {
      index_ = std::move(restored).value();
      index_recovery_state_ = IndexRecoveryState::kLoaded;
      return Status::success();
    }
    if (restored.error().code != ErrorCode::kCorruptionDetected) {
      return Status::failure(restored.error());
    }
  }

  auto rebuilt =
      index::rebuild_vector_index(config_.index, config_.metric, records_);
  if (!rebuilt) {
    return Status::failure(rebuilt.error());
  }
  index_ = std::move(rebuilt).value();
  index_recovery_state_ = IndexRecoveryState::kRebuilt;
  return Status::success();
}

Result<std::vector<std::byte>> Collection::serialize_index(
    std::uint64_t mutation_sequence) const {
  return index_->serialize(mutation_sequence);
}

std::vector<Record> Collection::active_records() const {
  std::vector<Record> active;
  active.reserve(active_size_);
  for (const auto& record : records_) {
    if (!record.deleted) {
      active.push_back(record);
    }
  }
  return active;
}

Result<Collection> Collection::compacted() const {
  auto created = Collection::create(config_);
  if (!created) {
    return created;
  }
  Collection compacted = std::move(created).value();
  for (const auto& record : records_) {
    if (record.deleted) {
      continue;
    }
    auto inserted = compacted.insert(
        record.external_id, record.vector, record.metadata,
        record.created_at);
    if (!inserted) {
      return Result<Collection>::failure(inserted.error());
    }
  }
  return Result<Collection>::success(std::move(compacted));
}

Result<std::vector<SearchResult>> Collection::search(std::span<const float> query,
                                                     std::size_t top_k,
                                                     const FilterExpression* filter,
                                                     const index::SearchOptions& options,
                                                     const SearchProjection& projection) const {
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

  auto candidates = index_->search(query, top_k, records_, filter, options);
  if (!candidates) {
    return Result<std::vector<SearchResult>>::failure(candidates.error());
  }

  std::vector<SearchResult> results;
  results.reserve(candidates.value().size());
  for (const auto& candidate : candidates.value()) {
    const auto record_index =
        static_cast<std::size_t>(candidate.internal_id.value);
    assert(record_index < records_.size());
    results.push_back({
        .internal_id = candidate.internal_id,
        .external_id = records_[record_index].external_id,
        .distance = candidate.distance,
        .vector = projection.include_vector
                      ? std::optional<std::vector<float>>(
                            records_[record_index].vector)
                      : std::nullopt,
        .metadata = projection.include_metadata
                        ? std::optional<Metadata>(
                              records_[record_index].metadata)
                        : std::nullopt,
    });
  }

  return Result<std::vector<SearchResult>>::success(std::move(results));
}

}  // namespace rune
