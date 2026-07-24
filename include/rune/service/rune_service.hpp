#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "rune/collection.hpp"
#include "rune/record.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"

namespace rune {

struct CollectionInfo {
  CollectionConfig config;
  std::size_t active_records;
  std::size_t allocated_records;
};

struct DatabaseStatus {
  std::size_t collections;
  std::size_t active_records;
  std::size_t allocated_records;
};

class RuneService {
 public:
  RuneService() = default;
  RuneService(const RuneService&) = delete;
  RuneService& operator=(const RuneService&) = delete;
  RuneService(RuneService&&) = delete;
  RuneService& operator=(RuneService&&) = delete;
  ~RuneService() = default;

  [[nodiscard]] Result<CollectionInfo> create_collection(CollectionConfig config);
  [[nodiscard]] std::vector<CollectionInfo> list_collections() const;
  [[nodiscard]] Result<CollectionInfo> get_collection(std::string_view name) const;
  [[nodiscard]] Status delete_collection(std::string_view name);

  [[nodiscard]] Result<InternalId> insert(std::string_view collection, ExternalId external_id,
                                          std::span<const float> vector);
  [[nodiscard]] Result<Record> get_record(std::string_view collection,
                                          std::string_view external_id) const;
  [[nodiscard]] Status delete_record(std::string_view collection,
                                     std::string_view external_id);
  [[nodiscard]] Result<std::vector<SearchResult>> search(std::string_view collection,
                                                          std::span<const float> query,
                                                          std::size_t top_k) const;

  [[nodiscard]] DatabaseStatus status() const;

 private:
  using CollectionMap = std::unordered_map<std::string, std::unique_ptr<Collection>>;

  mutable std::mutex mutex_;
  CollectionMap collections_;
};

}  // namespace rune
