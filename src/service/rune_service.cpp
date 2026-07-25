#include "rune/service/rune_service.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/index/vector_index.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/storage/serializer.hpp"
#include "rune/storage/storage_engine.hpp"
#include "rune/types.hpp"

namespace rune {
namespace {

CollectionInfo collection_info(const Collection& collection) {
  return {
      .config = collection.config(),
      .active_records = collection.active_size(),
      .allocated_records = collection.allocated_size(),
      .tombstone_records = collection.tombstone_size(),
      .tombstone_ratio = collection.tombstone_ratio(),
      .index_recovery = collection.index_recovery_state(),
  };
}

Error collection_not_found(std::string_view name) {
  return {
      ErrorCode::kCollectionNotFound,
      "collection '" + std::string(name) + "' was not found",
  };
}

Error replay_corruption(std::string_view collection, const Error& cause) {
  return {
      ErrorCode::kCorruptionDetected,
      "could not replay collection '" + std::string(collection) + "': " + cause.message,
  };
}

Error service_closed() {
  return {
      ErrorCode::kStorageError,
      "Rune service is closed",
  };
}

}  // namespace

RuneService::RuneService() = default;

Result<std::unique_ptr<RuneService>> RuneService::open(
    std::filesystem::path data_directory) {
  auto opened = storage::StorageEngine::open(std::move(data_directory));
  if (!opened) {
    return Result<std::unique_ptr<RuneService>>::failure(opened.error());
  }

  auto service = std::unique_ptr<RuneService>(
      new RuneService(std::move(opened).value()));
  const auto replay_status = service->replay_storage();
  if (!replay_status) {
    return Result<std::unique_ptr<RuneService>>::failure(replay_status.error());
  }
  return Result<std::unique_ptr<RuneService>>::success(std::move(service));
}

RuneService::RuneService(std::unique_ptr<storage::StorageEngine> storage)
    : storage_(std::move(storage)) {}

RuneService::~RuneService() {
  static_cast<void>(close());
}

Status RuneService::replay_storage() {
  for (auto& loaded : storage_->take_loaded_collections()) {
    auto created = Collection::create(loaded.config);
    if (!created) {
      return Status::failure(replay_corruption(loaded.config.name, created.error()));
    }
    auto collection =
        std::make_unique<CollectionEntry>(std::move(created).value());
    for (auto& mutation : loaded.mutations) {
      if (mutation.type == storage::MutationType::kInsert) {
        auto inserted = collection->collection.restore_insert(
            std::move(mutation.external_id), mutation.vector,
            std::move(mutation.metadata), mutation.created_at);
        if (!inserted) {
          return Status::failure(
              replay_corruption(loaded.config.name, inserted.error()));
        }
        continue;
      }

      const auto removed =
          collection->collection.restore_remove(mutation.external_id);
      if (!removed) {
        return Status::failure(
            replay_corruption(loaded.config.name, removed.error()));
      }
    }
    const auto index_status = collection->collection.restore_index(
        loaded.index_snapshot, loaded.final_mutation_sequence);
    if (!index_status) {
      return Status::failure(
          replay_corruption(loaded.config.name, index_status.error()));
    }
    collections_.emplace(loaded.config.name, std::move(collection));
  }
  return Status::success();
}

Result<CollectionInfo> RuneService::create_collection(CollectionConfig config) {
  std::unique_lock lock(registry_mutex_);
  if (closed_) {
    return Result<CollectionInfo>::failure(service_closed());
  }
  if (collections_.contains(config.name)) {
    return Result<CollectionInfo>::failure(
        {ErrorCode::kCollectionAlreadyExists,
         "collection '" + config.name + "' already exists"});
  }

  auto created = Collection::create(config);
  if (!created) {
    return Result<CollectionInfo>::failure(created.error());
  }

  auto collection =
      std::make_unique<CollectionEntry>(std::move(created).value());
  auto info = collection_info(collection->collection);
  if (storage_) {
    const auto storage_status = storage_->create_collection(info.config);
    if (!storage_status) {
      return Result<CollectionInfo>::failure(storage_status.error());
    }
  }
  collections_.emplace(info.config.name, std::move(collection));
  return Result<CollectionInfo>::success(std::move(info));
}

std::vector<CollectionInfo> RuneService::list_collections() const {
  std::shared_lock registry_lock(registry_mutex_);
  std::vector<CollectionInfo> collections;
  collections.reserve(collections_.size());
  for (const auto& [name, collection] : collections_) {
    static_cast<void>(name);
    std::shared_lock collection_lock(collection->mutex);
    collections.push_back(collection_info(collection->collection));
  }
  std::ranges::sort(collections, [](const CollectionInfo& left, const CollectionInfo& right) {
    return left.config.name < right.config.name;
  });
  return collections;
}

Result<CollectionInfo> RuneService::get_collection(std::string_view name) const {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<CollectionInfo>::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(name));
  if (iterator == collections_.end()) {
    return Result<CollectionInfo>::failure(collection_not_found(name));
  }
  std::shared_lock collection_lock(iterator->second->mutex);
  registry_lock.unlock();
  return Result<CollectionInfo>::success(
      collection_info(iterator->second->collection));
}

Status RuneService::delete_collection(std::string_view name) {
  std::unique_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Status::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(name));
  if (iterator == collections_.end()) {
    return Status::failure(collection_not_found(name));
  }
  std::unique_lock collection_lock(iterator->second->mutex);
  if (storage_) {
    const auto storage_status = storage_->delete_collection(name);
    if (!storage_status) {
      return storage_status;
    }
  }
  collection_lock.unlock();
  collections_.erase(iterator);
  return Status::success();
}

Result<InternalId> RuneService::insert(std::string_view collection, ExternalId external_id,
                                       std::span<const float> vector,
                                       Metadata metadata) {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<InternalId>::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<InternalId>::failure(collection_not_found(collection));
  }
  std::unique_lock collection_lock(iterator->second->mutex);
  Collection& in_memory_collection = iterator->second->collection;
  registry_lock.unlock();
  const auto validation =
      in_memory_collection.validate_insert(external_id, vector, metadata);
  if (!validation) {
    return Result<InternalId>::failure(validation.error());
  }
  const auto created_at = std::chrono::system_clock::time_point{
      std::chrono::duration_cast<std::chrono::system_clock::duration>(
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch()))};
  if (storage_) {
    const auto storage_status =
        storage_->append_insert(collection, external_id, vector, metadata,
                                created_at);
    if (!storage_status) {
      return Result<InternalId>::failure(storage_status.error());
    }
  }
  auto inserted =
      in_memory_collection.insert(std::move(external_id), vector,
                                  std::move(metadata), created_at);
  if (!inserted && storage_) {
    return Result<InternalId>::failure(
        {ErrorCode::kInternalError,
         "persisted insert could not be applied to the in-memory collection"});
  }
  return inserted;
}

Result<Record> RuneService::get_record(std::string_view collection,
                                       std::string_view external_id) const {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<Record>::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<Record>::failure(collection_not_found(collection));
  }
  std::shared_lock collection_lock(iterator->second->mutex);
  const Collection& in_memory_collection = iterator->second->collection;
  registry_lock.unlock();
  return in_memory_collection.get(external_id);
}

Status RuneService::delete_record(std::string_view collection,
                                  std::string_view external_id) {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Status::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Status::failure(collection_not_found(collection));
  }
  std::unique_lock collection_lock(iterator->second->mutex);
  Collection& in_memory_collection = iterator->second->collection;
  registry_lock.unlock();
  const auto existing = in_memory_collection.get(external_id);
  if (!existing) {
    return Status::failure(existing.error());
  }
  if (storage_) {
    const auto storage_status = storage_->append_delete(collection, existing.value().external_id);
    if (!storage_status) {
      return storage_status;
    }
  }
  const auto removed = in_memory_collection.remove(external_id);
  if (!removed && storage_) {
    return Status::failure(
        {ErrorCode::kInternalError,
         "persisted delete could not be applied to the in-memory collection"});
  }
  return removed;
}

Result<std::vector<SearchResult>> RuneService::search(std::string_view collection,
                                                      std::span<const float> query,
                                                      std::size_t top_k,
                                                      const FilterExpression* filter,
                                                      const index::SearchOptions& options,
                                                      const SearchProjection& projection) const {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<std::vector<SearchResult>>::failure(service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<std::vector<SearchResult>>::failure(collection_not_found(collection));
  }
  std::shared_lock collection_lock(iterator->second->mutex);
  const Collection& in_memory_collection = iterator->second->collection;
  registry_lock.unlock();
  return in_memory_collection.search(query, top_k, filter, options,
                                     projection);
}

DatabaseStatus RuneService::status() const {
  std::shared_lock registry_lock(registry_mutex_);
  DatabaseStatus status{
      .collections = collections_.size(),
      .active_records = 0,
      .allocated_records = 0,
      .tombstone_records = 0,
      .persistent = storage_ != nullptr,
      .previous_shutdown_was_clean =
          storage_ == nullptr || storage_->previous_shutdown_was_clean(),
      .record_cache = {},
  };
  for (const auto& [name, collection] : collections_) {
    std::shared_lock collection_lock(collection->mutex);
    status.active_records += collection->collection.active_size();
    status.allocated_records += collection->collection.allocated_size();
    status.tombstone_records +=
        collection->collection.tombstone_size();
    if (storage_) {
      const auto metrics = storage_->record_cache_metrics(name);
      if (metrics) {
        status.record_cache.hits += metrics.value().hits;
        status.record_cache.misses += metrics.value().misses;
        status.record_cache.evictions += metrics.value().evictions;
        status.record_cache.dirty_flushes +=
            metrics.value().dirty_flushes;
      }
    }
  }
  return status;
}

Result<CollectionMaintenanceStats> RuneService::maintenance_stats(
    std::string_view collection) const {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<CollectionMaintenanceStats>::failure(
        service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<CollectionMaintenanceStats>::failure(
        collection_not_found(collection));
  }
  std::shared_lock collection_lock(iterator->second->mutex);
  const Collection& in_memory_collection =
      iterator->second->collection;
  registry_lock.unlock();
  const auto active = in_memory_collection.active_records();
  storage::StorageMaintenanceStats storage_stats{};
  if (storage_) {
    auto measured =
        storage_->maintenance_stats(collection, active);
    if (!measured) {
      return Result<CollectionMaintenanceStats>::failure(
          measured.error());
    }
    storage_stats = measured.value();
  }
  return Result<CollectionMaintenanceStats>::success({
      .name = std::string(collection),
      .active_records = in_memory_collection.active_size(),
      .allocated_records = in_memory_collection.allocated_size(),
      .tombstone_records = in_memory_collection.tombstone_size(),
      .tombstone_ratio = in_memory_collection.tombstone_ratio(),
      .primary_logical_bytes =
          storage_stats.primary_logical_bytes,
      .primary_physical_bytes =
          storage_stats.primary_physical_bytes,
      .compacted_logical_bytes =
          storage_stats.compacted_logical_bytes,
      .compacted_physical_bytes =
          storage_stats.compacted_physical_bytes,
      .reclaimable_physical_bytes =
          storage_stats.reclaimable_physical_bytes,
  });
}

Result<CollectionCompactionResult> RuneService::compact_collection(
    std::string_view collection) {
  std::shared_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Result<CollectionCompactionResult>::failure(
        service_closed());
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<CollectionCompactionResult>::failure(
        collection_not_found(collection));
  }
  std::unique_lock collection_lock(iterator->second->mutex);
  Collection& current = iterator->second->collection;
  registry_lock.unlock();
  const std::size_t allocated_before = current.allocated_size();
  auto rebuilt = current.compacted();
  if (!rebuilt) {
    return Result<CollectionCompactionResult>::failure(
        rebuilt.error());
  }
  const auto active = rebuilt.value().active_records();
  storage::StorageCompactionResult storage_result{};
  if (storage_) {
    auto compacted = storage_->compact_collection(
        collection, active, rebuilt.value());
    if (!compacted) {
      return Result<CollectionCompactionResult>::failure(
          compacted.error());
    }
    storage_result = compacted.value();
  }
  const bool index_rebuilt =
      current.config().index.type == index::IndexType::kHnsw;
  current = std::move(rebuilt).value();
  const auto info = collection_info(current);
  return Result<CollectionCompactionResult>::success({
      .collection = info,
      .records_reclaimed =
          allocated_before - current.allocated_size(),
      .primary_bytes_before =
          storage_result.primary_bytes_before,
      .primary_bytes_after =
          storage_result.primary_bytes_after,
      .primary_bytes_reclaimed =
          storage_result.primary_bytes_reclaimed,
      .index_rebuilt = index_rebuilt,
  });
}

Status RuneService::flush() {
  std::unique_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Status::failure(service_closed());
  }
  if (!storage_) {
    return Status::success();
  }
  const auto snapshot_status = save_index_snapshots_locked();
  if (!snapshot_status) {
    return snapshot_status;
  }
  return storage_->flush();
}

Status RuneService::close() {
  std::unique_lock registry_lock(registry_mutex_);
  if (closed_) {
    return Status::success();
  }
  if (!storage_) {
    closed_ = true;
    return Status::success();
  }
  const auto snapshot_status = save_index_snapshots_locked();
  if (!snapshot_status) {
    return snapshot_status;
  }
  const auto close_status = storage_->close();
  if (close_status) {
    closed_ = true;
  }
  return close_status;
}

Status RuneService::save_index_snapshots_locked() {
  for (const auto& [name, collection] : collections_) {
    std::unique_lock collection_lock(collection->mutex);
    const auto status =
        storage_->save_index_snapshot(name, collection->collection);
    if (!status) {
      return status;
    }
  }
  return Status::success();
}

}  // namespace rune
