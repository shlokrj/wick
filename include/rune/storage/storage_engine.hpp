#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "rune/collection.hpp"
#include "rune/metadata.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/storage/buffer_pool.hpp"
#include "rune/storage/paged_file.hpp"
#include "rune/storage/serializer.hpp"
#include "rune/types.hpp"

namespace rune::storage {

inline constexpr std::uint32_t kManifestFormatVersion = 1;
inline constexpr std::string_view kIndexSnapshotFilename = "index.bin";
inline constexpr std::string_view kIndexSnapshotTemporaryFilename =
    ".index.bin.tmp";
inline constexpr std::string_view kWalFilename = "wal.log";
inline constexpr std::string_view kWalTemporaryFilename = ".wal.log.tmp";
inline constexpr std::string_view kCompactionBuildingPrefix =
    ".compaction-building-";
inline constexpr std::string_view kCompactionReadyPrefix =
    ".compaction-ready-";
inline constexpr std::string_view kCompactionBackupPrefix =
    ".compaction-backup-";

struct LoadedCollection {
  CollectionConfig config;
  std::vector<Mutation> mutations;
  std::vector<std::byte> index_snapshot;
  std::uint64_t final_mutation_sequence;
};

struct StorageMaintenanceStats {
  std::uint64_t primary_logical_bytes;
  std::uint64_t primary_physical_bytes;
  std::uint64_t compacted_logical_bytes;
  std::uint64_t compacted_physical_bytes;
  std::uint64_t reclaimable_physical_bytes;
};

struct StorageCompactionResult {
  std::uint64_t primary_bytes_before;
  std::uint64_t primary_bytes_after;
  std::uint64_t primary_bytes_reclaimed;
};

class StorageEngine {
 public:
  [[nodiscard]] static Result<std::unique_ptr<StorageEngine>> open(
      std::filesystem::path data_directory);

  StorageEngine(const StorageEngine&) = delete;
  StorageEngine& operator=(const StorageEngine&) = delete;
  StorageEngine(StorageEngine&&) = delete;
  StorageEngine& operator=(StorageEngine&&) = delete;
  ~StorageEngine();

  [[nodiscard]] std::vector<LoadedCollection> take_loaded_collections();

  [[nodiscard]] Status create_collection(const CollectionConfig& config);
  [[nodiscard]] Status delete_collection(std::string_view name);
  [[nodiscard]] Status append_insert(std::string_view collection, const ExternalId& external_id,
                                     std::span<const float> vector,
                                     const Metadata& metadata = {},
                                     std::chrono::system_clock::time_point created_at =
                                         std::chrono::system_clock::now());
  [[nodiscard]] Status append_delete(std::string_view collection,
                                     const ExternalId& external_id);
  [[nodiscard]] Status save_index_snapshot(
      std::string_view collection, const Collection& in_memory_collection);

  [[nodiscard]] Status flush();
  [[nodiscard]] Status close();

  [[nodiscard]] const std::filesystem::path& data_directory() const noexcept {
    return data_directory_;
  }
  [[nodiscard]] bool previous_shutdown_was_clean() const noexcept {
    return previous_shutdown_was_clean_;
  }
  [[nodiscard]] Result<BufferPoolMetrics> record_cache_metrics(
      std::string_view collection) const;
  [[nodiscard]] Result<StorageMaintenanceStats> maintenance_stats(
      std::string_view collection,
      std::span<const Record> active_records) const;
  [[nodiscard]] Result<StorageCompactionResult> compact_collection(
      std::string_view collection,
      std::span<const Record> active_records,
      const Collection& compacted_collection);

 private:
  struct CollectionState {
    CollectionConfig config;
    std::uint64_t next_sequence;
    std::uint64_t next_lsn;
    std::unique_ptr<PagedFile> records;
  };

  StorageEngine(std::filesystem::path data_directory, bool previous_shutdown_was_clean);

  [[nodiscard]] Status initialize();
  [[nodiscard]] Result<std::vector<LoadedCollection>> scan_collections();
  [[nodiscard]] Status append_mutation(std::string_view collection, Mutation mutation);
  [[nodiscard]] Status checkpoint_wal_locked(
      std::string_view collection, CollectionState& state);
  [[nodiscard]] Status flush_locked();

  std::filesystem::path data_directory_;
  bool previous_shutdown_was_clean_;
  bool closed_{false};
  bool failed_{false};
  bool allow_clean_close_{true};
  mutable std::mutex mutex_;
  std::unordered_map<std::string, CollectionState> collections_;
  std::vector<LoadedCollection> loaded_collections_;
};

}  // namespace rune::storage
