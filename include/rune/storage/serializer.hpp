#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "rune/collection.hpp"
#include "rune/metadata.hpp"
#include "rune/result.hpp"
#include "rune/types.hpp"

namespace rune::storage {

inline constexpr std::uint16_t kRecordsFileFormatVersion = 1;
inline constexpr std::uint16_t kLegacyMutationFrameFormatVersion = 1;
inline constexpr std::uint16_t kMutationFrameFormatVersion = 2;
inline constexpr std::size_t kRecordsFileHeaderBytes = 16;
inline constexpr std::size_t kMutationFrameHeaderBytes = 24;
inline constexpr std::size_t kMaxMutationPayloadBytes = 1U << 20U;

enum class MutationType : std::uint8_t {
  kInsert = 1,
  kDelete = 2,
};

struct Mutation {
  MutationType type;
  ExternalId external_id;
  std::vector<float> vector;
  std::uint64_t sequence;
  std::chrono::system_clock::time_point created_at{};
  Metadata metadata;
};

struct MutationFrameHeader {
  std::uint16_t format_version;
  MutationType type;
  std::uint32_t payload_bytes;
  std::uint32_t payload_checksum;
  std::uint64_t sequence;
};

[[nodiscard]] std::array<std::byte, kRecordsFileHeaderBytes> encode_records_file_header();
[[nodiscard]] Status validate_records_file_header(std::span<const std::byte> header);

[[nodiscard]] Result<std::vector<std::byte>> encode_mutation_frame(
    const Mutation& mutation, const CollectionConfig& config);
[[nodiscard]] Result<MutationFrameHeader> decode_mutation_frame_header(
    std::span<const std::byte> header);
[[nodiscard]] Result<Mutation> decode_mutation_payload(
    const MutationFrameHeader& header, std::span<const std::byte> payload,
    const CollectionConfig& config);

}  // namespace rune::storage
