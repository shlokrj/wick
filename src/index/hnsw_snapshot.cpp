#include "wick/index/hnsw_index.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "wick/common/checksum.hpp"
#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/record.hpp"
#include "wick/result.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"

namespace wick::index {
namespace {

constexpr std::array<std::byte, 8> kSnapshotMagic{
    std::byte{'R'}, std::byte{'N'}, std::byte{'H'}, std::byte{'N'},
    std::byte{'S'}, std::byte{'W'}, std::byte{0},   std::byte{0},
};
constexpr std::uint64_t kNoEntryPoint =
    std::numeric_limits<std::uint64_t>::max();
constexpr std::uint32_t kDeletedFlag = 1U;

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

void append_u16(std::vector<std::byte>& bytes, std::uint16_t value) {
  for (std::size_t offset = 0; offset < sizeof(value); ++offset) {
    bytes.push_back(
        static_cast<std::byte>((value >> (offset * 8U)) & 0xFFU));
  }
}

void append_u32(std::vector<std::byte>& bytes, std::uint32_t value) {
  for (std::size_t offset = 0; offset < sizeof(value); ++offset) {
    bytes.push_back(
        static_cast<std::byte>((value >> (offset * 8U)) & 0xFFU));
  }
}

void append_u64(std::vector<std::byte>& bytes, std::uint64_t value) {
  for (std::size_t offset = 0; offset < sizeof(value); ++offset) {
    bytes.push_back(
        static_cast<std::byte>((value >> (offset * 8U)) & 0xFFU));
  }
}

bool read_u16(std::span<const std::byte> bytes, std::size_t& offset,
              std::uint16_t& value) {
  if (offset > bytes.size() || bytes.size() - offset < sizeof(value)) {
    return false;
  }
  value = 0;
  for (std::size_t index = 0; index < sizeof(value); ++index) {
    value = static_cast<std::uint16_t>(
        value |
        (static_cast<std::uint32_t>(
             std::to_integer<std::uint8_t>(bytes[offset + index]))
         << (index * 8U)));
  }
  offset += sizeof(value);
  return true;
}

bool read_u32(std::span<const std::byte> bytes, std::size_t& offset,
              std::uint32_t& value) {
  if (offset > bytes.size() || bytes.size() - offset < sizeof(value)) {
    return false;
  }
  value = 0;
  for (std::size_t index = 0; index < sizeof(value); ++index) {
    value |= static_cast<std::uint32_t>(
                 std::to_integer<std::uint8_t>(bytes[offset + index]))
             << (index * 8U);
  }
  offset += sizeof(value);
  return true;
}

bool read_u64(std::span<const std::byte> bytes, std::size_t& offset,
              std::uint64_t& value) {
  if (offset > bytes.size() || bytes.size() - offset < sizeof(value)) {
    return false;
  }
  value = 0;
  for (std::size_t index = 0; index < sizeof(value); ++index) {
    value |= static_cast<std::uint64_t>(
                 std::to_integer<std::uint8_t>(bytes[offset + index]))
             << (index * 8U);
  }
  offset += sizeof(value);
  return true;
}

bool contains(std::span<const InternalId> values, InternalId value) {
  return std::ranges::find(values, value) != values.end();
}

}  // namespace

Result<std::vector<std::byte>> HnswIndex::serialize(
    std::uint64_t mutation_sequence) const {
  std::vector<std::byte> payload;
  for (const Node& node : nodes_) {
    if (node.level > kMaxHnswLevel ||
        node.level > std::numeric_limits<std::uint32_t>::max() ||
        node.neighbors.size() != node.level + 1U) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kInternalError,
           "HNSW graph contains an invalid node level"});
    }
    append_u32(payload, static_cast<std::uint32_t>(node.level));
    append_u32(payload, node.deleted ? kDeletedFlag : 0U);
    for (std::size_t level = 0; level <= node.level; ++level) {
      const auto& neighbors = node.neighbors[level];
      if (neighbors.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::vector<std::byte>>::failure(
            {ErrorCode::kInternalError,
             "HNSW neighbor list exceeds the snapshot format"});
      }
      append_u32(payload, static_cast<std::uint32_t>(neighbors.size()));
      for (const InternalId neighbor : neighbors) {
        append_u64(payload, neighbor.value);
      }
    }
    if (payload.size() >
        kMaxHnswSnapshotBytes - kHnswSnapshotHeaderBytes) {
      return Result<std::vector<std::byte>>::failure(
          {ErrorCode::kStorageError,
           "HNSW snapshot exceeds the Phase 6 size limit"});
    }
  }

  std::vector<std::byte> header;
  header.reserve(kHnswSnapshotHeaderBytes);
  header.insert(header.end(), kSnapshotMagic.begin(), kSnapshotMagic.end());
  append_u16(header, kHnswSnapshotFormatVersion);
  append_u16(header,
             static_cast<std::uint16_t>(kHnswSnapshotHeaderBytes));
  append_u32(header, 0);
  append_u64(header, mutation_sequence);
  append_u64(header, static_cast<std::uint64_t>(nodes_.size()));
  append_u64(header, static_cast<std::uint64_t>(active_size_));
  append_u64(header,
             entry_point_.has_value() ? entry_point_->value : kNoEntryPoint);
  append_u32(header, static_cast<std::uint32_t>(max_level_));
  append_u32(header, 0);
  append_u64(header, static_cast<std::uint64_t>(payload.size()));
  append_u32(header, crc32(payload));
  append_u32(header, crc32(header));
  if (header.size() != kHnswSnapshotHeaderBytes) {
    return Result<std::vector<std::byte>>::failure(
        {ErrorCode::kInternalError,
         "HNSW snapshot header size is inconsistent"});
  }

  header.insert(header.end(), payload.begin(), payload.end());
  return Result<std::vector<std::byte>>::success(std::move(header));
}

Result<std::unique_ptr<HnswIndex>> HnswIndex::restore(
    std::span<const std::byte> snapshot, const HnswConfig& config,
    vector::DistanceMetric metric, std::span<const Record> records,
    std::uint64_t expected_mutation_sequence) {
  if (snapshot.size() < kHnswSnapshotHeaderBytes ||
      snapshot.size() > kMaxHnswSnapshotBytes) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot size is invalid"));
  }
  if (!std::ranges::equal(kSnapshotMagic,
                          snapshot.first(kSnapshotMagic.size()))) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot magic is invalid"));
  }

  std::size_t offset = kSnapshotMagic.size();
  std::uint16_t version = 0;
  std::uint16_t header_bytes = 0;
  std::uint32_t flags = 0;
  std::uint64_t mutation_sequence = 0;
  std::uint64_t node_count_u64 = 0;
  std::uint64_t active_count_u64 = 0;
  std::uint64_t entry_point_u64 = 0;
  std::uint32_t max_level_u32 = 0;
  std::uint32_t reserved = 0;
  std::uint64_t payload_bytes_u64 = 0;
  std::uint32_t payload_checksum = 0;
  std::uint32_t header_checksum = 0;
  if (!read_u16(snapshot, offset, version) ||
      !read_u16(snapshot, offset, header_bytes) ||
      !read_u32(snapshot, offset, flags) ||
      !read_u64(snapshot, offset, mutation_sequence) ||
      !read_u64(snapshot, offset, node_count_u64) ||
      !read_u64(snapshot, offset, active_count_u64) ||
      !read_u64(snapshot, offset, entry_point_u64) ||
      !read_u32(snapshot, offset, max_level_u32) ||
      !read_u32(snapshot, offset, reserved) ||
      !read_u64(snapshot, offset, payload_bytes_u64) ||
      !read_u32(snapshot, offset, payload_checksum) ||
      !read_u32(snapshot, offset, header_checksum)) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot header is truncated"));
  }
  if (version != kHnswSnapshotFormatVersion ||
      header_bytes != kHnswSnapshotHeaderBytes || flags != 0 ||
      reserved != 0 || offset != kHnswSnapshotHeaderBytes) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot header is unsupported"));
  }
  if (crc32(snapshot.first(kHnswSnapshotHeaderBytes -
                           sizeof(header_checksum))) != header_checksum) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot header checksum does not match"));
  }
  if (mutation_sequence != expected_mutation_sequence) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot is stale"));
  }
  if (payload_bytes_u64 >
          static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()) ||
      payload_bytes_u64 != snapshot.size() - kHnswSnapshotHeaderBytes) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot payload length is invalid"));
  }
  const auto payload = snapshot.subspan(kHnswSnapshotHeaderBytes);
  if (crc32(payload) != payload_checksum) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot payload checksum does not match"));
  }
  if (node_count_u64 != records.size() ||
      node_count_u64 >
          static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()) ||
      active_count_u64 > node_count_u64 ||
      max_level_u32 > kMaxHnswLevel) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot counts are inconsistent with records"));
  }

  auto restored = std::make_unique<HnswIndex>(config, metric);
  restored->nodes_.reserve(records.size());
  std::size_t payload_offset = 0;
  std::size_t observed_active = 0;
  for (std::size_t node_index = 0; node_index < records.size();
       ++node_index) {
    std::uint32_t level_u32 = 0;
    std::uint32_t node_flags = 0;
    if (!read_u32(payload, payload_offset, level_u32) ||
        !read_u32(payload, payload_offset, node_flags) ||
        level_u32 > kMaxHnswLevel ||
        (node_flags & ~kDeletedFlag) != 0U) {
      return Result<std::unique_ptr<HnswIndex>>::failure(
          corruption("HNSW snapshot node header is invalid"));
    }
    if (restored->random_level() != level_u32) {
      return Result<std::unique_ptr<HnswIndex>>::failure(
          corruption("HNSW snapshot levels do not match the configured seed"));
    }
    const bool deleted = (node_flags & kDeletedFlag) != 0U;
    if (records[node_index].internal_id.value != node_index ||
        records[node_index].deleted != deleted) {
      return Result<std::unique_ptr<HnswIndex>>::failure(
          corruption("HNSW snapshot tombstones do not match records"));
    }

    Node node{
        .level = level_u32,
        .neighbors =
            std::vector<std::vector<InternalId>>(level_u32 + 1U),
        .deleted = deleted,
    };
    for (std::size_t level = 0; level <= level_u32; ++level) {
      std::uint32_t degree = 0;
      if (!read_u32(payload, payload_offset, degree)) {
        return Result<std::unique_ptr<HnswIndex>>::failure(
            corruption("HNSW snapshot neighbor list is truncated"));
      }
      const std::size_t degree_limit =
          level == 0 ? config.m * 2U : config.m;
      if (degree > degree_limit) {
        return Result<std::unique_ptr<HnswIndex>>::failure(
            corruption("HNSW snapshot neighbor degree exceeds its limit"));
      }
      auto& neighbors = node.neighbors[level];
      neighbors.reserve(degree);
      for (std::uint32_t neighbor_index = 0; neighbor_index < degree;
           ++neighbor_index) {
        std::uint64_t neighbor_id = 0;
        if (!read_u64(payload, payload_offset, neighbor_id) ||
            neighbor_id >= node_count_u64 ||
            neighbor_id == node_index ||
            contains(neighbors, InternalId{neighbor_id})) {
          return Result<std::unique_ptr<HnswIndex>>::failure(
              corruption("HNSW snapshot contains an invalid neighbor"));
        }
        neighbors.push_back(InternalId{neighbor_id});
      }
    }
    observed_active += deleted ? 0U : 1U;
    restored->nodes_.push_back(std::move(node));
  }
  if (payload_offset != payload.size() ||
      observed_active != active_count_u64) {
    return Result<std::unique_ptr<HnswIndex>>::failure(
        corruption("HNSW snapshot payload has inconsistent trailing data"));
  }

  if (restored->nodes_.empty()) {
    if (entry_point_u64 != kNoEntryPoint || active_count_u64 != 0 ||
        max_level_u32 != 0) {
      return Result<std::unique_ptr<HnswIndex>>::failure(
          corruption("empty HNSW snapshot has invalid graph state"));
    }
  } else {
    if (entry_point_u64 >= node_count_u64 ||
        restored->nodes_[static_cast<std::size_t>(entry_point_u64)].level !=
            max_level_u32) {
      return Result<std::unique_ptr<HnswIndex>>::failure(
          corruption("HNSW snapshot entry point is invalid"));
    }
    restored->entry_point_ = InternalId{entry_point_u64};
  }

  for (std::size_t node_index = 0; node_index < restored->nodes_.size();
       ++node_index) {
    const Node& node = restored->nodes_[node_index];
    for (std::size_t level = 0; level <= node.level; ++level) {
      for (const InternalId neighbor : node.neighbors[level]) {
        if (restored->nodes_[static_cast<std::size_t>(neighbor.value)].level <
            level) {
          return Result<std::unique_ptr<HnswIndex>>::failure(
              corruption("HNSW snapshot neighbor is absent from its layer"));
        }
      }
    }
  }

  restored->max_level_ = max_level_u32;
  restored->active_size_ = observed_active;
  return Result<std::unique_ptr<HnswIndex>>::success(std::move(restored));
}

}  // namespace wick::index
