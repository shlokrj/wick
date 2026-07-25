#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "rune/collection.hpp"
#include "rune/index/vector_index.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"

namespace rune {

namespace storage {
class StorageEngine;
}

struct CollectionInfo {
  CollectionConfig config;
  std::size_t active_records;
  std::size_t allocated_records;
  std::size_t tombstone_records;
  double tombstone_ratio;
  IndexRecoveryState index_recovery;
};

struct RecordCacheStatus {
  std::uint64_t hits{0};
  std::uint64_t misses{0};
  std::uint64_t evictions{0};
  std::uint64_t dirty_flushes{0};

  [[nodiscard]] double hit_rate() const noexcept {
    const auto accesses = hits + misses;
    return accesses == 0
               ? 0.0
               : static_cast<double>(hits) /
                     static_cast<double>(accesses);
  }
};

struct DatabaseStatus {
  std::size_t collections;
  std::size_t active_records;
  std::size_t allocated_records;
  std::size_t tombstone_records;
  bool persistent;
  bool previous_shutdown_was_clean;
  RecordCacheStatus record_cache;
};

struct CollectionMaintenanceStats {
  std::string name;
  std::size_t active_records;
  std::size_t allocated_records;
  std::size_t tombstone_records;
  double tombstone_ratio;
  std::uint64_t primary_logical_bytes;
  std::uint64_t primary_physical_bytes;
  std::uint64_t compacted_logical_bytes;
  std::uint64_t compacted_physical_bytes;
  std::uint64_t reclaimable_physical_bytes;
};

struct CollectionCompactionResult {
  CollectionInfo collection;
  std::size_t records_reclaimed;
  std::uint64_t primary_bytes_before;
  std::uint64_t primary_bytes_after;
  std::uint64_t primary_bytes_reclaimed;
  bool index_rebuilt;
};

class RuneService {
 public:
  RuneService();
  [[nodiscard]] static Result<std::unique_ptr<RuneService>> open(
      std::filesystem::path data_directory);

  RuneService(const RuneService&) = delete;
  RuneService& operator=(const RuneService&) = delete;
  RuneService(RuneService&&) = delete;
  RuneService& operator=(RuneService&&) = delete;
  ~RuneService();

  [[nodiscard]] Result<CollectionInfo> create_collection(CollectionConfig config);
  [[nodiscard]] std::vector<CollectionInfo> list_collections() const;
  [[nodiscard]] Result<CollectionInfo> get_collection(std::string_view name) const;
  [[nodiscard]] Status delete_collection(std::string_view name);

  [[nodiscard]] Result<InternalId> insert(std::string_view collection, ExternalId external_id,
                                          std::span<const float> vector,
                                          Metadata metadata = {});
  [[nodiscard]] Result<Record> get_record(std::string_view collection,
                                          std::string_view external_id) const;
  [[nodiscard]] Status delete_record(std::string_view collection,
                                     std::string_view external_id);
  [[nodiscard]] Result<std::vector<SearchResult>> search(std::string_view collection,
                                                          std::span<const float> query,
                                                          std::size_t top_k,
                                                          const FilterExpression* filter =
                                                              nullptr,
                                                          const index::SearchOptions& options =
                                                              {},
                                                          const SearchProjection& projection =
                                                              {}) const;

  [[nodiscard]] DatabaseStatus status() const;
  [[nodiscard]] Result<CollectionMaintenanceStats> maintenance_stats(
      std::string_view collection) const;
  [[nodiscard]] Result<CollectionCompactionResult> compact_collection(
      std::string_view collection);
  [[nodiscard]] Status flush();
 [[nodiscard]] Status close();

 private:
  struct CollectionEntry {
    explicit CollectionEntry(Collection value)
        : collection(std::move(value)) {}

    mutable std::shared_mutex mutex;
    Collection collection;
  };

  using CollectionMap =
      std::unordered_map<std::string, std::unique_ptr<CollectionEntry>>;

  explicit RuneService(std::unique_ptr<storage::StorageEngine> storage);
  [[nodiscard]] Status replay_storage();
  [[nodiscard]] Status save_index_snapshots_locked();

  mutable std::shared_mutex registry_mutex_;
  CollectionMap collections_;
  std::unique_ptr<storage::StorageEngine> storage_;
  bool closed_{false};
};

}  // namespace rune
