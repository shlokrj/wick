#include "rune/service/rune_service.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"

namespace rune {
namespace {

CollectionInfo collection_info(const Collection& collection) {
  return {
      .config = collection.config(),
      .active_records = collection.active_size(),
      .allocated_records = collection.allocated_size(),
  };
}

Error collection_not_found(std::string_view name) {
  return {
      ErrorCode::kCollectionNotFound,
      "collection '" + std::string(name) + "' was not found",
  };
}

}  // namespace

Result<CollectionInfo> RuneService::create_collection(CollectionConfig config) {
  std::scoped_lock lock(mutex_);
  if (collections_.contains(config.name)) {
    return Result<CollectionInfo>::failure(
        {ErrorCode::kCollectionAlreadyExists,
         "collection '" + config.name + "' already exists"});
  }

  auto created = Collection::create(config);
  if (!created) {
    return Result<CollectionInfo>::failure(created.error());
  }

  auto collection = std::make_unique<Collection>(std::move(created).value());
  auto info = collection_info(*collection);
  collections_.emplace(info.config.name, std::move(collection));
  return Result<CollectionInfo>::success(std::move(info));
}

std::vector<CollectionInfo> RuneService::list_collections() const {
  std::scoped_lock lock(mutex_);
  std::vector<CollectionInfo> collections;
  collections.reserve(collections_.size());
  for (const auto& [name, collection] : collections_) {
    static_cast<void>(name);
    collections.push_back(collection_info(*collection));
  }
  std::ranges::sort(collections, [](const CollectionInfo& left, const CollectionInfo& right) {
    return left.config.name < right.config.name;
  });
  return collections;
}

Result<CollectionInfo> RuneService::get_collection(std::string_view name) const {
  std::scoped_lock lock(mutex_);
  const auto iterator = collections_.find(std::string(name));
  if (iterator == collections_.end()) {
    return Result<CollectionInfo>::failure(collection_not_found(name));
  }
  return Result<CollectionInfo>::success(collection_info(*iterator->second));
}

Status RuneService::delete_collection(std::string_view name) {
  std::scoped_lock lock(mutex_);
  const auto erased = collections_.erase(std::string(name));
  if (erased == 0) {
    return Status::failure(collection_not_found(name));
  }
  return Status::success();
}

Result<InternalId> RuneService::insert(std::string_view collection, ExternalId external_id,
                                       std::span<const float> vector) {
  std::scoped_lock lock(mutex_);
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<InternalId>::failure(collection_not_found(collection));
  }
  return iterator->second->insert(std::move(external_id), vector);
}

Result<Record> RuneService::get_record(std::string_view collection,
                                       std::string_view external_id) const {
  std::scoped_lock lock(mutex_);
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<Record>::failure(collection_not_found(collection));
  }
  return iterator->second->get(external_id);
}

Status RuneService::delete_record(std::string_view collection,
                                  std::string_view external_id) {
  std::scoped_lock lock(mutex_);
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Status::failure(collection_not_found(collection));
  }
  return iterator->second->remove(external_id);
}

Result<std::vector<SearchResult>> RuneService::search(std::string_view collection,
                                                      std::span<const float> query,
                                                      std::size_t top_k) const {
  std::scoped_lock lock(mutex_);
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Result<std::vector<SearchResult>>::failure(collection_not_found(collection));
  }
  return iterator->second->search(query, top_k);
}

DatabaseStatus RuneService::status() const {
  std::scoped_lock lock(mutex_);
  DatabaseStatus status{
      .collections = collections_.size(),
      .active_records = 0,
      .allocated_records = 0,
  };
  for (const auto& [name, collection] : collections_) {
    static_cast<void>(name);
    status.active_records += collection->active_size();
    status.allocated_records += collection->allocated_size();
  }
  return status;
}

}  // namespace rune
