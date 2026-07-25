#include "rune/storage/storage_engine.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>

#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/index/hnsw_index.hpp"
#include "rune/index/index_config.hpp"
#include "rune/result.hpp"
#include "rune/storage/page.hpp"
#include "rune/storage/paged_file.hpp"
#include "rune/storage/serializer.hpp"
#include "rune/types.hpp"
#include "rune/vector/distance.hpp"
#include "rune/wal/log_record.hpp"

namespace rune::storage {
namespace {

using Json = nlohmann::json;

constexpr std::string_view kManifestFilename = "manifest.json";
constexpr std::string_view kRecordsFilename = "records.dat";
constexpr std::string_view kRecordsMigrationTemporaryFilename =
    ".records.dat.pages.tmp";
constexpr std::string_view kCleanMarkerFilename = ".clean-shutdown";
constexpr std::string_view kCleanMarkerTemporaryFilename = ".clean-shutdown.tmp";
constexpr std::size_t kMaxManifestBytes = 64U << 10U;

class FileDescriptor {
 public:
  explicit FileDescriptor(int descriptor = -1) : descriptor_(descriptor) {}
  FileDescriptor(const FileDescriptor&) = delete;
  FileDescriptor& operator=(const FileDescriptor&) = delete;
  FileDescriptor(FileDescriptor&& other) noexcept
      : descriptor_(std::exchange(other.descriptor_, -1)) {}
  FileDescriptor& operator=(FileDescriptor&& other) noexcept {
    if (this != &other) {
      reset();
      descriptor_ = std::exchange(other.descriptor_, -1);
    }
    return *this;
  }
  ~FileDescriptor() { reset(); }

  [[nodiscard]] int get() const noexcept { return descriptor_; }
  [[nodiscard]] bool valid() const noexcept { return descriptor_ >= 0; }

 private:
  void reset() noexcept {
    if (descriptor_ >= 0) {
      static_cast<void>(::close(descriptor_));
      descriptor_ = -1;
    }
  }

  int descriptor_;
};

Error storage_error(std::string message) {
  return {ErrorCode::kStorageError, std::move(message)};
}

Error corruption(std::string message) {
  return {ErrorCode::kCorruptionDetected, std::move(message)};
}

std::string errno_message(std::string_view operation) {
  return std::string(operation) + ": " + std::strerror(errno);
}

Result<FileDescriptor> open_file(const std::filesystem::path& path, int flags,
                                 mode_t mode = 0) {
  int descriptor = -1;
  do {
    descriptor = mode == 0 ? ::open(path.c_str(), flags) : ::open(path.c_str(), flags, mode);
  } while (descriptor < 0 && errno == EINTR);
  if (descriptor < 0) {
    return Result<FileDescriptor>::failure(storage_error(errno_message("open failed")));
  }
  return Result<FileDescriptor>::success(FileDescriptor(descriptor));
}

Status write_all(int descriptor, std::span<const std::byte> bytes) {
  std::size_t written = 0;
  while (written < bytes.size()) {
    const auto result =
        ::write(descriptor, bytes.data() + written, bytes.size() - written);
    if (result < 0 && errno == EINTR) {
      continue;
    }
    if (result < 0) {
      return Status::failure(storage_error(errno_message("write failed")));
    }
    if (result == 0) {
      return Status::failure(storage_error("write made no progress"));
    }
    written += static_cast<std::size_t>(result);
  }
  return Status::success();
}

Result<std::size_t> read_at_most(int descriptor, std::span<std::byte> bytes,
                                 std::uint64_t offset) {
  if (offset > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
    return Result<std::size_t>::failure(storage_error("file offset exceeds platform limit"));
  }

  std::size_t read_bytes = 0;
  while (read_bytes < bytes.size()) {
    const auto current_offset =
        static_cast<off_t>(offset + static_cast<std::uint64_t>(read_bytes));
    const auto result =
        ::pread(descriptor, bytes.data() + read_bytes, bytes.size() - read_bytes, current_offset);
    if (result < 0 && errno == EINTR) {
      continue;
    }
    if (result < 0) {
      return Result<std::size_t>::failure(storage_error(errno_message("read failed")));
    }
    if (result == 0) {
      break;
    }
    read_bytes += static_cast<std::size_t>(result);
  }
  return Result<std::size_t>::success(read_bytes);
}

Status sync_file(int descriptor) {
  int result = -1;
  do {
    result = ::fsync(descriptor);
  } while (result < 0 && errno == EINTR);
  if (result < 0) {
    return Status::failure(storage_error(errno_message("file sync failed")));
  }
  return Status::success();
}

Status sync_directory(const std::filesystem::path& path) {
  auto directory = open_file(path, O_RDONLY | O_DIRECTORY);
  if (!directory) {
    return Status::failure(directory.error());
  }
  return sync_file(directory.value().get());
}

Status truncate_file(int descriptor, std::uint64_t size) {
  if (size > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) {
    return Status::failure(storage_error("truncate size exceeds platform limit"));
  }
  int result = -1;
  do {
    result = ::ftruncate(descriptor, static_cast<off_t>(size));
  } while (result < 0 && errno == EINTR);
  if (result < 0) {
    return Status::failure(storage_error(errno_message("truncate failed")));
  }
  return sync_file(descriptor);
}

Status write_new_file(const std::filesystem::path& path, std::span<const std::byte> bytes) {
  auto file = open_file(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (!file) {
    return Status::failure(file.error());
  }
  const auto write_status = write_all(file.value().get(), bytes);
  if (!write_status) {
    return write_status;
  }
  return sync_file(file.value().get());
}

Status append_file(const std::filesystem::path& path, std::span<const std::byte> bytes) {
  auto file = open_file(path, O_WRONLY | O_APPEND);
  if (!file) {
    return Status::failure(file.error());
  }
  const auto write_status = write_all(file.value().get(), bytes);
  if (!write_status) {
    return write_status;
  }
  return sync_file(file.value().get());
}

Result<std::vector<std::byte>> read_small_file(const std::filesystem::path& path,
                                               std::size_t maximum_bytes) {
  auto file = open_file(path, O_RDONLY);
  if (!file) {
    return Result<std::vector<std::byte>>::failure(file.error());
  }
  struct stat metadata {};
  if (::fstat(file.value().get(), &metadata) != 0) {
    return Result<std::vector<std::byte>>::failure(
        storage_error(errno_message("file metadata read failed")));
  }
  if (metadata.st_size < 0 ||
      static_cast<std::uint64_t>(metadata.st_size) > maximum_bytes) {
    return Result<std::vector<std::byte>>::failure(
        corruption("file size exceeds its configured limit"));
  }

  std::vector<std::byte> contents(static_cast<std::size_t>(metadata.st_size));
  auto read = read_at_most(file.value().get(), contents, 0);
  if (!read) {
    return Result<std::vector<std::byte>>::failure(read.error());
  }
  if (read.value() != contents.size()) {
    return Result<std::vector<std::byte>>::failure(corruption("file was truncated while reading"));
  }
  return Result<std::vector<std::byte>>::success(std::move(contents));
}

Status write_text_file(const std::filesystem::path& path, std::string_view text) {
  return write_new_file(path, std::as_bytes(std::span(text)));
}

Result<vector::DistanceMetric> parse_metric(std::string_view value) {
  if (value == "cosine") {
    return Result<vector::DistanceMetric>::success(vector::DistanceMetric::kCosine);
  }
  if (value == "euclidean") {
    return Result<vector::DistanceMetric>::success(vector::DistanceMetric::kEuclidean);
  }
  if (value == "dot_product") {
    return Result<vector::DistanceMetric>::success(vector::DistanceMetric::kDotProduct);
  }
  return Result<vector::DistanceMetric>::failure(
      corruption("manifest distance metric is invalid"));
}

Result<std::size_t> manifest_size(const Json& object,
                                  std::string_view field) {
  const auto value = object.at(std::string(field)).get<std::uint64_t>();
  if (value > std::numeric_limits<std::size_t>::max()) {
    return Result<std::size_t>::failure(
        corruption("collection manifest field '" + std::string(field) +
                   "' exceeds platform limits"));
  }
  return Result<std::size_t>::success(static_cast<std::size_t>(value));
}

Result<index::IndexConfig> parse_index_config(const Json& manifest) {
  const Json& index_json = manifest.at("index");
  if (!index_json.is_object()) {
    return Result<index::IndexConfig>::failure(
        corruption("collection manifest index must be an object"));
  }
  const auto type = index_json.at("type").get<std::string>();
  if (type == "exact") {
    return Result<index::IndexConfig>::success({});
  }
  if (type != "hnsw") {
    return Result<index::IndexConfig>::failure(
        corruption("collection manifest index type is unsupported"));
  }

  auto m = manifest_size(index_json, "m");
  auto ef_construction = manifest_size(index_json, "ef_construction");
  auto ef_search = manifest_size(index_json, "ef_search");
  if (!m) {
    return Result<index::IndexConfig>::failure(m.error());
  }
  if (!ef_construction) {
    return Result<index::IndexConfig>::failure(ef_construction.error());
  }
  if (!ef_search) {
    return Result<index::IndexConfig>::failure(ef_search.error());
  }
  return Result<index::IndexConfig>::success({
      .type = index::IndexType::kHnsw,
      .hnsw =
          {
              .m = m.value(),
              .ef_construction = ef_construction.value(),
              .ef_search = ef_search.value(),
              .seed = index_json.at("seed").get<std::uint64_t>(),
          },
  });
}

Json index_json(const index::IndexConfig& config) {
  if (config.type == index::IndexType::kExact) {
    return {{"type", "exact"}};
  }
  return {
      {"type", "hnsw"},
      {"m", config.hnsw.m},
      {"ef_construction", config.hnsw.ef_construction},
      {"ef_search", config.hnsw.ef_search},
      {"seed", config.hnsw.seed},
  };
}

Result<CollectionConfig> read_manifest(const std::filesystem::path& directory,
                                       std::string_view expected_name) {
  auto contents = read_small_file(directory / kManifestFilename, kMaxManifestBytes);
  if (!contents) {
    return Result<CollectionConfig>::failure(contents.error());
  }
  if (contents.value().empty()) {
    return Result<CollectionConfig>::failure(
        corruption("collection manifest is empty"));
  }
  const std::string text(reinterpret_cast<const char*>(contents.value().data()),
                         contents.value().size());
  Json manifest = Json::parse(text, nullptr, false);
  if (manifest.is_discarded() || !manifest.is_object()) {
    return Result<CollectionConfig>::failure(corruption("collection manifest is not valid JSON"));
  }

  try {
    if (!manifest.contains("format_version") ||
        manifest.at("format_version").get<std::uint32_t>() != kManifestFormatVersion) {
      return Result<CollectionConfig>::failure(
          corruption("collection manifest version is unsupported"));
    }
    const auto name = manifest.at("name").get<std::string>();
    if (name != expected_name) {
      return Result<CollectionConfig>::failure(
          corruption("collection manifest name does not match its directory"));
    }
    const auto dimensions_u64 = manifest.at("dimensions").get<std::uint64_t>();
    if (dimensions_u64 > std::numeric_limits<std::size_t>::max()) {
      return Result<CollectionConfig>::failure(
          corruption("collection manifest dimensions exceed platform limits"));
    }
    const auto metric_name = manifest.at("distance_metric").get<std::string>();
    auto metric = parse_metric(metric_name);
    if (!metric) {
      return Result<CollectionConfig>::failure(metric.error());
    }
    auto index_config = parse_index_config(manifest);
    if (!index_config) {
      return Result<CollectionConfig>::failure(index_config.error());
    }

    CollectionConfig config{
        .name = name,
        .dimensions = static_cast<std::size_t>(dimensions_u64),
        .metric = metric.value(),
        .index = index_config.value(),
    };
    auto validated = Collection::create(config);
    if (!validated) {
      return Result<CollectionConfig>::failure(
          corruption("collection manifest configuration is invalid: " +
                     validated.error().message));
    }
    return Result<CollectionConfig>::success(std::move(config));
  } catch (const Json::exception&) {
    return Result<CollectionConfig>::failure(
        corruption("collection manifest fields have invalid types"));
  }
}

Json manifest_json(const CollectionConfig& config) {
  const auto created_at = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
  return {
      {"format_version", kManifestFormatVersion},
      {"name", config.name},
      {"dimensions", config.dimensions},
      {"distance_metric", vector::to_string(config.metric)},
      {"index", index_json(config.index)},
      {"created_at_unix_ms", created_at},
  };
}

Result<std::vector<Mutation>> scan_legacy_records_file(
    const std::filesystem::path& path,
    const CollectionConfig& config) {
  auto file = open_file(path, O_RDWR);
  if (!file) {
    return Result<std::vector<Mutation>>::failure(file.error());
  }

  std::array<std::byte, kRecordsFileHeaderBytes> file_header{};
  auto file_header_read = read_at_most(file.value().get(), file_header, 0);
  if (!file_header_read) {
    return Result<std::vector<Mutation>>::failure(file_header_read.error());
  }
  if (file_header_read.value() != file_header.size()) {
    return Result<std::vector<Mutation>>::failure(
        corruption("records file header is truncated"));
  }
  const auto file_header_status = validate_records_file_header(file_header);
  if (!file_header_status) {
    return Result<std::vector<Mutation>>::failure(file_header_status.error());
  }

  std::vector<Mutation> mutations;
  std::uint64_t offset = kRecordsFileHeaderBytes;
  std::uint64_t expected_sequence = 1;
  while (true) {
    const std::uint64_t frame_start = offset;
    std::array<std::byte, kMutationFrameHeaderBytes> frame_header_bytes{};
    auto frame_header_read =
        read_at_most(file.value().get(), frame_header_bytes, frame_start);
    if (!frame_header_read) {
      return Result<std::vector<Mutation>>::failure(frame_header_read.error());
    }
    if (frame_header_read.value() == 0) {
      break;
    }
    if (frame_header_read.value() != frame_header_bytes.size()) {
      const auto truncate_status = truncate_file(file.value().get(), frame_start);
      if (!truncate_status) {
        return Result<std::vector<Mutation>>::failure(truncate_status.error());
      }
      break;
    }

    auto frame_header = decode_mutation_frame_header(frame_header_bytes);
    if (!frame_header) {
      return Result<std::vector<Mutation>>::failure(frame_header.error());
    }
    if (frame_header.value().sequence != expected_sequence) {
      return Result<std::vector<Mutation>>::failure(
          corruption("mutation sequence is not contiguous"));
    }
    offset += kMutationFrameHeaderBytes;

    std::vector<std::byte> payload(frame_header.value().payload_bytes);
    auto payload_read = read_at_most(file.value().get(), payload, offset);
    if (!payload_read) {
      return Result<std::vector<Mutation>>::failure(payload_read.error());
    }
    if (payload_read.value() != payload.size()) {
      const auto truncate_status = truncate_file(file.value().get(), frame_start);
      if (!truncate_status) {
        return Result<std::vector<Mutation>>::failure(truncate_status.error());
      }
      break;
    }

    auto mutation = decode_mutation_payload(frame_header.value(), payload, config);
    if (!mutation) {
      return Result<std::vector<Mutation>>::failure(mutation.error());
    }
    mutations.push_back(std::move(mutation).value());
    offset += payload.size();
    ++expected_sequence;
  }
  return Result<std::vector<Mutation>>::success(std::move(mutations));
}

Result<std::vector<Mutation>> scan_paged_records_file(
    PagedFile& file, const CollectionConfig& config) {
  std::array<std::byte, kRecordsFileHeaderBytes> file_header{};
  auto file_header_read = file.read_at_most(file_header, 0);
  if (!file_header_read) {
    return Result<std::vector<Mutation>>::failure(
        file_header_read.error());
  }
  if (file_header_read.value() != file_header.size()) {
    return Result<std::vector<Mutation>>::failure(
        corruption("records file header is truncated"));
  }
  const auto file_header_status =
      validate_records_file_header(file_header);
  if (!file_header_status) {
    return Result<std::vector<Mutation>>::failure(
        file_header_status.error());
  }

  std::vector<Mutation> mutations;
  std::uint64_t offset = kRecordsFileHeaderBytes;
  std::uint64_t expected_sequence = 1;
  while (true) {
    const std::uint64_t frame_start = offset;
    std::array<std::byte, kMutationFrameHeaderBytes>
        frame_header_bytes{};
    auto frame_header_read =
        file.read_at_most(frame_header_bytes, frame_start);
    if (!frame_header_read) {
      return Result<std::vector<Mutation>>::failure(
          frame_header_read.error());
    }
    if (frame_header_read.value() == 0) {
      break;
    }
    if (frame_header_read.value() != frame_header_bytes.size()) {
      const auto truncate_status = file.truncate(frame_start);
      if (!truncate_status) {
        return Result<std::vector<Mutation>>::failure(
            truncate_status.error());
      }
      break;
    }

    auto frame_header =
        decode_mutation_frame_header(frame_header_bytes);
    if (!frame_header) {
      return Result<std::vector<Mutation>>::failure(
          frame_header.error());
    }
    if (frame_header.value().sequence != expected_sequence) {
      return Result<std::vector<Mutation>>::failure(
          corruption("mutation sequence is not contiguous"));
    }
    offset += kMutationFrameHeaderBytes;

    std::vector<std::byte> payload(
        frame_header.value().payload_bytes);
    auto payload_read = file.read_at_most(payload, offset);
    if (!payload_read) {
      return Result<std::vector<Mutation>>::failure(
          payload_read.error());
    }
    if (payload_read.value() != payload.size()) {
      const auto truncate_status = file.truncate(frame_start);
      if (!truncate_status) {
        return Result<std::vector<Mutation>>::failure(
            truncate_status.error());
      }
      break;
    }

    auto mutation = decode_mutation_payload(
        frame_header.value(), payload, config);
    if (!mutation) {
      return Result<std::vector<Mutation>>::failure(
          mutation.error());
    }
    mutations.push_back(std::move(mutation).value());
    offset += payload.size();
    ++expected_sequence;
  }
  return Result<std::vector<Mutation>>::success(
      std::move(mutations));
}

struct OpenedRecords {
  std::unique_ptr<PagedFile> file;
  std::vector<Mutation> mutations;
};

Result<std::unique_ptr<PagedFile>> migrate_legacy_records_file(
    const std::filesystem::path& path,
    const CollectionConfig& config,
    const std::vector<Mutation>& mutations) {
  const auto temporary =
      path.parent_path() /
      std::string(kRecordsMigrationTemporaryFilename);
  std::error_code error;
  std::filesystem::remove(temporary, error);
  if (error) {
    return Result<std::unique_ptr<PagedFile>>::failure(
        storage_error(
            "failed to clean the temporary paged records file"));
  }
  auto paged = PagedFile::open(
      temporary, kDefaultBufferPoolCapacity,
      PageFileMode::kCreateNew);
  if (!paged) {
    return Result<std::unique_ptr<PagedFile>>::failure(
        paged.error());
  }
  const auto file_header = encode_records_file_header();
  auto append_status = paged.value()->append(file_header);
  if (!append_status) {
    std::filesystem::remove(temporary, error);
    return Result<std::unique_ptr<PagedFile>>::failure(
        append_status.error());
  }
  for (const auto& mutation : mutations) {
    auto frame = encode_mutation_frame(mutation, config);
    if (!frame) {
      std::filesystem::remove(temporary, error);
      return Result<std::unique_ptr<PagedFile>>::failure(
          frame.error());
    }
    append_status = paged.value()->append(frame.value());
    if (!append_status) {
      std::filesystem::remove(temporary, error);
      return Result<std::unique_ptr<PagedFile>>::failure(
          append_status.error());
    }
  }
  const auto flush_status = paged.value()->flush();
  if (!flush_status) {
    std::filesystem::remove(temporary, error);
    return Result<std::unique_ptr<PagedFile>>::failure(
        flush_status.error());
  }
  paged.value().reset();

  std::filesystem::rename(temporary, path, error);
  if (error) {
    std::filesystem::remove(temporary, error);
    return Result<std::unique_ptr<PagedFile>>::failure(
        storage_error("failed to publish the paged records file"));
  }
  const auto directory_sync = sync_directory(path.parent_path());
  if (!directory_sync) {
    return Result<std::unique_ptr<PagedFile>>::failure(
        directory_sync.error());
  }
  return PagedFile::open(
      path, kDefaultBufferPoolCapacity,
      PageFileMode::kOpenExisting);
}

Result<std::uint64_t> compacted_logical_size(
    const CollectionConfig& config,
    std::span<const Record> active_records) {
  std::uint64_t logical_size = kRecordsFileHeaderBytes;
  std::uint64_t sequence = 1;
  for (const auto& record : active_records) {
    if (record.deleted) {
      return Result<std::uint64_t>::failure(
          {ErrorCode::kInvalidArgument,
           "compaction input contains a deleted record"});
    }
    auto frame = encode_mutation_frame(
        {
            .type = MutationType::kInsert,
            .external_id = record.external_id,
            .vector = record.vector,
            .sequence = sequence,
            .created_at = record.created_at,
            .metadata = record.metadata,
        },
        config);
    if (!frame) {
      return Result<std::uint64_t>::failure(frame.error());
    }
    if (frame.value().size() >
        std::numeric_limits<std::uint64_t>::max() - logical_size) {
      return Result<std::uint64_t>::failure(
          storage_error("compacted records size exceeds the storage limit"));
    }
    logical_size += frame.value().size();
    ++sequence;
  }
  return Result<std::uint64_t>::success(logical_size);
}

Result<std::uint64_t> physical_size_for_logical(
    std::uint64_t logical_size) {
  const std::uint64_t pages =
      logical_size == 0
          ? 0
          : (logical_size - 1U) / kPagePayloadBytes + 1U;
  if (pages >
      std::numeric_limits<std::uint64_t>::max() / kPageSize) {
    return Result<std::uint64_t>::failure(
        storage_error("compacted page count exceeds the storage limit"));
  }
  return Result<std::uint64_t>::success(pages * kPageSize);
}

Result<OpenedRecords> open_records_file(
    const std::filesystem::path& path,
    const CollectionConfig& config) {
  const auto temporary =
      path.parent_path() /
      std::string(kRecordsMigrationTemporaryFilename);
  std::error_code error;
  std::filesystem::remove(temporary, error);
  if (error) {
    return Result<OpenedRecords>::failure(
        storage_error(
            "failed to remove a temporary paged records file"));
  }

  auto physical = open_file(path, O_RDONLY);
  if (!physical) {
    return Result<OpenedRecords>::failure(physical.error());
  }
  std::array<std::byte, kPageMagic.size()> magic{};
  auto magic_read =
      read_at_most(physical.value().get(), magic, 0);
  if (!magic_read) {
    return Result<OpenedRecords>::failure(magic_read.error());
  }
  const bool paged_format =
      magic_read.value() == magic.size() &&
      std::ranges::equal(magic, kPageMagic);
  if (paged_format) {
    auto paged = PagedFile::open(
        path, kDefaultBufferPoolCapacity,
        PageFileMode::kOpenExisting);
    if (!paged) {
      return Result<OpenedRecords>::failure(paged.error());
    }
    auto mutations =
        scan_paged_records_file(*paged.value(), config);
    if (!mutations) {
      return Result<OpenedRecords>::failure(mutations.error());
    }
    return Result<OpenedRecords>::success({
        .file = std::move(paged).value(),
        .mutations = std::move(mutations).value(),
    });
  }

  auto mutations = scan_legacy_records_file(path, config);
  if (!mutations) {
    return Result<OpenedRecords>::failure(mutations.error());
  }
  auto paged =
      migrate_legacy_records_file(path, config, mutations.value());
  if (!paged) {
    return Result<OpenedRecords>::failure(paged.error());
  }
  return Result<OpenedRecords>::success({
      .file = std::move(paged).value(),
      .mutations = std::move(mutations).value(),
  });
}

struct WalScanResult {
  std::uint64_t checkpoint_sequence;
  std::uint64_t next_lsn;
  std::vector<Mutation> committed_mutations;
};

struct PendingWalMutation {
  Mutation mutation;
  std::uint64_t transaction_id;
  std::uint64_t lsn;
  std::uint64_t frame_start;
};

Result<std::vector<std::byte>> encode_checkpoint_wal(
    std::uint64_t mutation_sequence, std::uint64_t lsn) {
  auto checkpoint = wal::encode_log_record({
      .type = wal::LogRecordType::kCheckpoint,
      .lsn = lsn,
      .transaction_id = 0,
      .mutation_sequence = mutation_sequence,
      .payload = {},
  });
  if (!checkpoint) {
    return Result<std::vector<std::byte>>::failure(checkpoint.error());
  }

  const auto header = wal::encode_wal_file_header();
  std::vector<std::byte> contents;
  contents.reserve(header.size() + checkpoint.value().size());
  contents.insert(contents.end(), header.begin(), header.end());
  contents.insert(contents.end(), checkpoint.value().begin(),
                  checkpoint.value().end());
  return Result<std::vector<std::byte>>::success(std::move(contents));
}

Status publish_wal_checkpoint(const std::filesystem::path& directory,
                              std::uint64_t mutation_sequence,
                              std::uint64_t lsn) {
  auto contents = encode_checkpoint_wal(mutation_sequence, lsn);
  if (!contents) {
    return Status::failure(contents.error());
  }

  const auto temporary =
      directory / std::string(kWalTemporaryFilename);
  const auto final = directory / std::string(kWalFilename);
  std::error_code error;
  std::filesystem::remove(temporary, error);
  if (error) {
    return Status::failure(
        storage_error("failed to clean the temporary WAL"));
  }
  const auto write_status = write_new_file(temporary, contents.value());
  if (!write_status) {
    std::filesystem::remove(temporary, error);
    return write_status;
  }
  std::filesystem::rename(temporary, final, error);
  if (error) {
    std::filesystem::remove(temporary, error);
    return Status::failure(
        storage_error("failed to publish the WAL checkpoint"));
  }
  return sync_directory(directory);
}

Status ensure_wal_exists(const std::filesystem::path& directory,
                         std::uint64_t primary_sequence) {
  const auto temporary =
      directory / std::string(kWalTemporaryFilename);
  std::error_code error;
  std::filesystem::remove(temporary, error);
  if (error) {
    return Status::failure(
        storage_error("failed to remove a temporary WAL"));
  }

  const auto path = directory / std::string(kWalFilename);
  const bool exists = std::filesystem::exists(path, error);
  if (error) {
    return Status::failure(storage_error("failed to inspect the WAL"));
  }
  if (!exists) {
    return publish_wal_checkpoint(directory, primary_sequence, 1);
  }
  if (std::filesystem::is_symlink(path, error) ||
      !std::filesystem::is_regular_file(path, error)) {
    if (error) {
      return Status::failure(
          storage_error("failed to inspect the WAL file type"));
    }
    return Status::failure(
        corruption("WAL path is not a regular file"));
  }
  return Status::success();
}

Result<Mutation> decode_wal_mutation(
    const wal::LogRecord& record, const CollectionConfig& config) {
  if (record.payload.size() < kMutationFrameHeaderBytes) {
    return Result<Mutation>::failure(
        corruption("WAL mutation payload is too short"));
  }
  const auto bytes = std::span(record.payload);
  auto header = decode_mutation_frame_header(
      bytes.first(kMutationFrameHeaderBytes));
  if (!header) {
    return Result<Mutation>::failure(header.error());
  }
  if (record.payload.size() !=
      kMutationFrameHeaderBytes + header.value().payload_bytes) {
    return Result<Mutation>::failure(
        corruption("WAL mutation frame length is invalid"));
  }
  const MutationType expected_type =
      record.type == wal::LogRecordType::kInsert
          ? MutationType::kInsert
          : MutationType::kDelete;
  if (header.value().type != expected_type ||
      header.value().sequence != record.mutation_sequence) {
    return Result<Mutation>::failure(
        corruption("WAL mutation does not match its record header"));
  }
  return decode_mutation_payload(
      header.value(), bytes.subspan(kMutationFrameHeaderBytes), config);
}

Result<WalScanResult> scan_wal_file(
    const std::filesystem::path& path,
    const CollectionConfig& config) {
  auto file = open_file(path, O_RDWR);
  if (!file) {
    return Result<WalScanResult>::failure(file.error());
  }

  std::array<std::byte, wal::kWalFileHeaderBytes> file_header{};
  auto file_header_read =
      read_at_most(file.value().get(), file_header, 0);
  if (!file_header_read) {
    return Result<WalScanResult>::failure(file_header_read.error());
  }
  if (file_header_read.value() != file_header.size()) {
    return Result<WalScanResult>::failure(
        corruption("WAL file header is truncated"));
  }
  const auto file_header_status =
      wal::validate_wal_file_header(file_header);
  if (!file_header_status) {
    return Result<WalScanResult>::failure(file_header_status.error());
  }

  std::uint64_t offset = wal::kWalFileHeaderBytes;
  std::uint64_t checkpoint_sequence = 0;
  std::uint64_t expected_lsn = 0;
  std::uint64_t expected_mutation_sequence = 0;
  bool saw_checkpoint = false;
  std::optional<PendingWalMutation> pending;
  std::vector<Mutation> committed;
  while (true) {
    const std::uint64_t frame_start = offset;
    std::array<std::byte, wal::kWalRecordHeaderBytes>
        record_header_bytes{};
    auto header_read = read_at_most(file.value().get(),
                                    record_header_bytes, frame_start);
    if (!header_read) {
      return Result<WalScanResult>::failure(header_read.error());
    }
    if (header_read.value() == 0) {
      break;
    }
    if (header_read.value() != record_header_bytes.size()) {
      const auto truncate_status =
          truncate_file(file.value().get(), frame_start);
      if (!truncate_status) {
        return Result<WalScanResult>::failure(truncate_status.error());
      }
      break;
    }

    auto record_header =
        wal::decode_log_record_header(record_header_bytes);
    if (!record_header) {
      return Result<WalScanResult>::failure(record_header.error());
    }
    offset += wal::kWalRecordHeaderBytes;
    std::vector<std::byte> payload(record_header.value().payload_bytes);
    auto payload_read =
        read_at_most(file.value().get(), payload, offset);
    if (!payload_read) {
      return Result<WalScanResult>::failure(payload_read.error());
    }
    if (payload_read.value() != payload.size()) {
      const auto truncate_status =
          truncate_file(file.value().get(), frame_start);
      if (!truncate_status) {
        return Result<WalScanResult>::failure(truncate_status.error());
      }
      break;
    }
    auto record = wal::decode_log_record(
        record_header.value(), record_header_bytes, payload);
    if (!record) {
      return Result<WalScanResult>::failure(record.error());
    }
    offset += payload.size();

    if (!saw_checkpoint) {
      if (record.value().type != wal::LogRecordType::kCheckpoint) {
        return Result<WalScanResult>::failure(
            corruption("WAL does not begin with a checkpoint"));
      }
      saw_checkpoint = true;
      checkpoint_sequence = record.value().mutation_sequence;
      if (record.value().lsn ==
          std::numeric_limits<std::uint64_t>::max() ||
          checkpoint_sequence ==
              std::numeric_limits<std::uint64_t>::max()) {
        return Result<WalScanResult>::failure(
            corruption("WAL checkpoint counters are exhausted"));
      }
      expected_lsn = record.value().lsn + 1U;
      expected_mutation_sequence = checkpoint_sequence + 1U;
      continue;
    }

    if (record.value().lsn != expected_lsn) {
      return Result<WalScanResult>::failure(
          corruption("WAL LSN is not contiguous"));
    }
    if (expected_lsn == std::numeric_limits<std::uint64_t>::max()) {
      return Result<WalScanResult>::failure(
          corruption("WAL LSN is exhausted"));
    }
    ++expected_lsn;

    if (record.value().type == wal::LogRecordType::kInsert ||
        record.value().type == wal::LogRecordType::kDelete) {
      if (pending.has_value()) {
        return Result<WalScanResult>::failure(
            corruption("WAL contains interleaved transactions"));
      }
      if (record.value().mutation_sequence !=
          expected_mutation_sequence) {
        return Result<WalScanResult>::failure(
            corruption("WAL mutation sequence is not contiguous"));
      }
      auto mutation = decode_wal_mutation(record.value(), config);
      if (!mutation) {
        return Result<WalScanResult>::failure(mutation.error());
      }
      pending = PendingWalMutation{
          .mutation = std::move(mutation).value(),
          .transaction_id = record.value().transaction_id,
          .lsn = record.value().lsn,
          .frame_start = frame_start,
      };
      continue;
    }

    if (record.value().type != wal::LogRecordType::kCommit ||
        !pending.has_value()) {
      return Result<WalScanResult>::failure(
          corruption("WAL transaction state is invalid"));
    }
    if (record.value().transaction_id != pending->transaction_id ||
        record.value().mutation_sequence !=
            pending->mutation.sequence) {
      return Result<WalScanResult>::failure(
          corruption("WAL commit does not match its mutation"));
    }
    committed.push_back(std::move(pending->mutation));
    pending.reset();
    if (expected_mutation_sequence ==
        std::numeric_limits<std::uint64_t>::max()) {
      return Result<WalScanResult>::failure(
          corruption("WAL mutation sequence is exhausted"));
    }
    ++expected_mutation_sequence;
  }

  if (!saw_checkpoint) {
    return Result<WalScanResult>::failure(
        corruption("WAL checkpoint is missing"));
  }
  if (pending.has_value()) {
    const auto truncate_status =
        truncate_file(file.value().get(), pending->frame_start);
    if (!truncate_status) {
      return Result<WalScanResult>::failure(truncate_status.error());
    }
    expected_lsn = pending->lsn;
  }
  return Result<WalScanResult>::success({
      .checkpoint_sequence = checkpoint_sequence,
      .next_lsn = expected_lsn,
      .committed_mutations = std::move(committed),
  });
}

bool mutations_equal(const Mutation& left, const Mutation& right) {
  return left.type == right.type &&
         left.external_id == right.external_id &&
         left.vector == right.vector &&
         left.sequence == right.sequence &&
         left.created_at == right.created_at &&
         left.metadata == right.metadata;
}

Status recover_from_wal(PagedFile& records,
                        const CollectionConfig& config,
                        std::vector<Mutation>& primary_mutations,
                        const WalScanResult& wal_scan) {
  const auto primary_sequence =
      static_cast<std::uint64_t>(primary_mutations.size());
  if (wal_scan.checkpoint_sequence > primary_sequence) {
    return Status::failure(
        corruption("WAL checkpoint is newer than primary storage"));
  }
  const std::uint64_t primary_after_checkpoint =
      primary_sequence - wal_scan.checkpoint_sequence;
  if (primary_after_checkpoint >
      wal_scan.committed_mutations.size()) {
    return Status::failure(
        corruption("primary storage contains a mutation missing from WAL"));
  }

  for (std::size_t index = 0;
       index < static_cast<std::size_t>(primary_after_checkpoint);
       ++index) {
    const std::size_t primary_index =
        static_cast<std::size_t>(wal_scan.checkpoint_sequence) + index;
    if (!mutations_equal(primary_mutations[primary_index],
                         wal_scan.committed_mutations[index])) {
      return Status::failure(
          corruption("primary mutation does not match its WAL record"));
    }
  }

  bool appended = false;
  for (std::size_t index =
           static_cast<std::size_t>(primary_after_checkpoint);
       index < wal_scan.committed_mutations.size(); ++index) {
    const Mutation& mutation = wal_scan.committed_mutations[index];
    if (mutation.sequence != primary_mutations.size() + 1U) {
      return Status::failure(
          corruption("WAL redo sequence is not contiguous"));
    }
    auto frame = encode_mutation_frame(mutation, config);
    if (!frame) {
      return Status::failure(frame.error());
    }
    const auto append_status = records.append(frame.value());
    if (!append_status) {
      return append_status;
    }
    primary_mutations.push_back(mutation);
    appended = true;
  }
  if (appended) {
    return records.flush();
  }
  return Status::success();
}

Result<std::vector<std::byte>> read_index_snapshot(
    const std::filesystem::path& directory,
    const CollectionConfig& config) {
  std::error_code error;
  const auto temporary =
      directory / std::string(kIndexSnapshotTemporaryFilename);
  std::filesystem::remove(temporary, error);
  if (error) {
    return Result<std::vector<std::byte>>::failure(
        storage_error("failed to remove a temporary index snapshot"));
  }
  if (config.index.type != index::IndexType::kHnsw) {
    return Result<std::vector<std::byte>>::success({});
  }

  const auto snapshot = directory / std::string(kIndexSnapshotFilename);
  const bool exists = std::filesystem::exists(snapshot, error);
  if (error) {
    return Result<std::vector<std::byte>>::failure(
        storage_error("failed to inspect the HNSW snapshot"));
  }
  if (!exists) {
    return Result<std::vector<std::byte>>::success({});
  }
  if (std::filesystem::is_symlink(snapshot, error) ||
      !std::filesystem::is_regular_file(snapshot, error)) {
    if (error) {
      return Result<std::vector<std::byte>>::failure(
          storage_error("failed to inspect the HNSW snapshot type"));
    }
    return Result<std::vector<std::byte>>::success({});
  }

  auto contents = read_small_file(snapshot, index::kMaxHnswSnapshotBytes);
  if (!contents && contents.error().code == ErrorCode::kCorruptionDetected) {
    return Result<std::vector<std::byte>>::success({});
  }
  return contents;
}

bool has_temporary_prefix(std::string_view name) {
  return name.starts_with(".creating-") || name.starts_with(".deleted-");
}

struct CompactionArtifacts {
  bool building{false};
  bool ready{false};
  bool backup{false};
};

bool valid_compaction_collection_name(std::string_view name) {
  if (name.empty() || name.size() > kMaxCollectionNameBytes) {
    return false;
  }
  return std::ranges::all_of(name, [](char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9') ||
           character == '_' || character == '-';
  });
}

Result<std::pair<std::string, int>> parse_compaction_artifact(
    std::string_view name) {
  constexpr int kBuilding = 1;
  constexpr int kReady = 2;
  constexpr int kBackup = 3;
  std::string_view suffix;
  int type = 0;
  if (name.starts_with(kCompactionBuildingPrefix)) {
    suffix = name.substr(kCompactionBuildingPrefix.size());
    type = kBuilding;
  } else if (name.starts_with(kCompactionReadyPrefix)) {
    suffix = name.substr(kCompactionReadyPrefix.size());
    type = kReady;
  } else if (name.starts_with(kCompactionBackupPrefix)) {
    suffix = name.substr(kCompactionBackupPrefix.size());
    type = kBackup;
  } else {
    return Result<std::pair<std::string, int>>::success({"", 0});
  }
  if (!valid_compaction_collection_name(suffix)) {
    return Result<std::pair<std::string, int>>::failure(
        corruption("compaction artifact has an invalid collection name"));
  }
  return Result<std::pair<std::string, int>>::success(
      {std::string(suffix), type});
}

Status remove_storage_directory(const std::filesystem::path& path,
                                std::string_view description) {
  std::error_code error;
  std::filesystem::remove_all(path, error);
  if (error) {
    return Status::failure(
        storage_error("failed to remove " + std::string(description)));
  }
  return Status::success();
}

Status recover_compaction_directories(
    const std::filesystem::path& root) {
  std::unordered_map<std::string, CompactionArtifacts> artifacts;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
    if (error) {
      return Status::failure(
          storage_error(
              "failed to inspect compaction artifacts"));
    }
    const auto name = entry.path().filename().string();
    auto parsed = parse_compaction_artifact(name);
    if (!parsed) {
      return Status::failure(parsed.error());
    }
    if (parsed.value().second == 0) {
      continue;
    }
    if (entry.is_symlink(error) || !entry.is_directory(error)) {
      return Status::failure(
          corruption(
              "compaction artifact is not a regular directory"));
    }
    auto& artifact = artifacts[parsed.value().first];
    if (parsed.value().second == 1) {
      artifact.building = true;
    } else if (parsed.value().second == 2) {
      artifact.ready = true;
    } else {
      artifact.backup = true;
    }
  }

  bool changed = false;
  for (const auto& [name, artifact] : artifacts) {
    const auto final = root / name;
    const auto building =
        root / (std::string(kCompactionBuildingPrefix) + name);
    const auto ready =
        root / (std::string(kCompactionReadyPrefix) + name);
    const auto backup =
        root / (std::string(kCompactionBackupPrefix) + name);
    if (artifact.building) {
      const auto removed =
          remove_storage_directory(building,
                                   "an incomplete compaction directory");
      if (!removed) {
        return removed;
      }
      changed = true;
    }

    const bool final_exists = std::filesystem::exists(final, error);
    if (error) {
      return Status::failure(
          storage_error(
              "failed to inspect a compacted collection"));
    }
    if (final_exists) {
      if (std::filesystem::is_symlink(final, error) ||
          !std::filesystem::is_directory(final, error)) {
        return Status::failure(
            corruption(
                "compacted collection path is not a regular directory"));
      }
      if (artifact.ready) {
        const auto removed =
            remove_storage_directory(ready,
                                     "a stale ready compaction directory");
        if (!removed) {
          return removed;
        }
        changed = true;
      }
      if (artifact.backup) {
        const auto removed =
            remove_storage_directory(backup,
                                     "a stale compaction backup");
        if (!removed) {
          return removed;
        }
        changed = true;
      }
      continue;
    }

    if (artifact.ready) {
      std::filesystem::rename(ready, final, error);
      if (error) {
        return Status::failure(
            storage_error(
                "failed to promote a ready compacted collection"));
      }
      changed = true;
      if (artifact.backup) {
        const auto removed =
            remove_storage_directory(backup,
                                     "a superseded compaction backup");
        if (!removed) {
          return removed;
        }
      }
      continue;
    }
    if (artifact.backup) {
      std::filesystem::rename(backup, final, error);
      if (error) {
        return Status::failure(
            storage_error(
                "failed to restore a compaction backup"));
      }
      changed = true;
    }
  }
  return changed ? sync_directory(root) : Status::success();
}

Status remove_temporary_directories(const std::filesystem::path& root) {
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
    if (error) {
      return Status::failure(storage_error("failed to inspect the data directory"));
    }
    const auto name = entry.path().filename().string();
    if (!has_temporary_prefix(name)) {
      continue;
    }
    if (entry.is_symlink(error) || !entry.is_directory(error)) {
      return Status::failure(
          corruption("temporary storage entry is not a regular directory"));
    }
    std::filesystem::remove_all(entry.path(), error);
    if (error) {
      return Status::failure(storage_error("failed to clean a temporary storage directory"));
    }
  }
  return Status::success();
}

}  // namespace

Result<std::unique_ptr<StorageEngine>> StorageEngine::open(
    std::filesystem::path data_directory) {
  std::error_code error;
  const bool existed = std::filesystem::exists(data_directory, error);
  if (error) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("failed to inspect the data directory"));
  }
  std::filesystem::create_directories(data_directory, error);
  if (error) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("failed to create the data directory"));
  }
  if (std::filesystem::is_symlink(data_directory, error) ||
      !std::filesystem::is_directory(data_directory, error)) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("data directory must be a regular directory"));
  }

  auto canonical = std::filesystem::weakly_canonical(data_directory, error);
  if (error) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("failed to resolve the data directory"));
  }
  const bool empty = std::filesystem::is_empty(canonical, error);
  if (error) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("failed to inspect the data directory contents"));
  }
  const bool marker_exists =
      std::filesystem::exists(canonical / kCleanMarkerFilename, error);
  if (error) {
    return Result<std::unique_ptr<StorageEngine>>::failure(
        storage_error("failed to inspect the clean shutdown marker"));
  }
  const bool previous_clean = !existed || empty || marker_exists;

  auto engine =
      std::unique_ptr<StorageEngine>(new StorageEngine(std::move(canonical), previous_clean));
  const auto initialize_status = engine->initialize();
  if (!initialize_status) {
    engine->allow_clean_close_ = false;
    return Result<std::unique_ptr<StorageEngine>>::failure(initialize_status.error());
  }
  return Result<std::unique_ptr<StorageEngine>>::success(std::move(engine));
}

StorageEngine::StorageEngine(std::filesystem::path data_directory,
                             bool previous_shutdown_was_clean)
    : data_directory_(std::move(data_directory)),
      previous_shutdown_was_clean_(previous_shutdown_was_clean) {}

StorageEngine::~StorageEngine() {
  if (allow_clean_close_) {
    static_cast<void>(close());
  }
}

Status StorageEngine::initialize() {
  const auto compaction_recovery =
      recover_compaction_directories(data_directory_);
  if (!compaction_recovery) {
    return compaction_recovery;
  }
  const auto cleanup_status = remove_temporary_directories(data_directory_);
  if (!cleanup_status) {
    return cleanup_status;
  }

  auto loaded = scan_collections();
  if (!loaded) {
    return Status::failure(loaded.error());
  }
  loaded_collections_ = std::move(loaded).value();

  std::error_code error;
  std::filesystem::remove(data_directory_ / kCleanMarkerFilename, error);
  if (error) {
    return Status::failure(storage_error("failed to remove the clean shutdown marker"));
  }
  std::filesystem::remove(data_directory_ / kCleanMarkerTemporaryFilename, error);
  if (error) {
    return Status::failure(storage_error("failed to remove a temporary shutdown marker"));
  }
  return sync_directory(data_directory_);
}

Result<std::vector<LoadedCollection>> StorageEngine::scan_collections() {
  std::vector<std::filesystem::path> directories;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(data_directory_, error)) {
    if (error) {
      return Result<std::vector<LoadedCollection>>::failure(
          storage_error("failed to inspect the data directory"));
    }
    const auto name = entry.path().filename().string();
    if (name.starts_with(".")) {
      continue;
    }
    if (entry.is_symlink(error) || !entry.is_directory(error)) {
      return Result<std::vector<LoadedCollection>>::failure(
          corruption("visible storage entry is not a collection directory"));
    }
    directories.push_back(entry.path());
  }
  std::ranges::sort(directories);

  std::vector<LoadedCollection> loaded;
  loaded.reserve(directories.size());
  for (const auto& directory : directories) {
    const auto name = directory.filename().string();
    auto config = read_manifest(directory, name);
    if (!config) {
      return Result<std::vector<LoadedCollection>>::failure(config.error());
    }
    auto records =
        open_records_file(directory / kRecordsFilename, config.value());
    if (!records) {
      return Result<std::vector<LoadedCollection>>::failure(
          records.error());
    }
    if (records.value().mutations.size() >
        std::numeric_limits<std::uint64_t>::max()) {
      return Result<std::vector<LoadedCollection>>::failure(
          corruption("primary mutation count exceeds the WAL format"));
    }
    const auto wal_status = ensure_wal_exists(
        directory,
        static_cast<std::uint64_t>(
            records.value().mutations.size()));
    if (!wal_status) {
      return Result<std::vector<LoadedCollection>>::failure(
          wal_status.error());
    }
    auto wal_scan = scan_wal_file(
        directory / std::string(kWalFilename), config.value());
    if (!wal_scan) {
      return Result<std::vector<LoadedCollection>>::failure(
          wal_scan.error());
    }
    const auto recovery_status = recover_from_wal(
        *records.value().file, config.value(),
        records.value().mutations, wal_scan.value());
    if (!recovery_status) {
      return Result<std::vector<LoadedCollection>>::failure(
          recovery_status.error());
    }
    auto index_snapshot = read_index_snapshot(directory, config.value());
    if (!index_snapshot) {
      return Result<std::vector<LoadedCollection>>::failure(
          index_snapshot.error());
    }

    const std::uint64_t next_sequence =
        static_cast<std::uint64_t>(
            records.value().mutations.size()) +
        1U;
    collections_.emplace(name,
                         CollectionState{.config = config.value(),
                                         .next_sequence = next_sequence,
                                         .next_lsn =
                                             wal_scan.value().next_lsn,
                                         .records = std::move(
                                             records.value().file)});
    loaded.push_back({
        .config = std::move(config).value(),
        .mutations = std::move(records.value().mutations),
        .index_snapshot = std::move(index_snapshot).value(),
        .final_mutation_sequence = next_sequence - 1U,
    });
  }
  return Result<std::vector<LoadedCollection>>::success(std::move(loaded));
}

std::vector<LoadedCollection> StorageEngine::take_loaded_collections() {
  std::scoped_lock lock(mutex_);
  return std::exchange(loaded_collections_, {});
}

Result<BufferPoolMetrics> StorageEngine::record_cache_metrics(
    std::string_view collection) const {
  std::scoped_lock lock(mutex_);
  const auto found = collections_.find(std::string(collection));
  if (found == collections_.end()) {
    return Result<BufferPoolMetrics>::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(collection) +
             "' was not found"});
  }
  return Result<BufferPoolMetrics>::success(
      found->second.records->metrics());
}

Result<StorageMaintenanceStats> StorageEngine::maintenance_stats(
    std::string_view collection,
    std::span<const Record> active_records) const {
  std::scoped_lock lock(mutex_);
  const auto found = collections_.find(std::string(collection));
  if (found == collections_.end()) {
    return Result<StorageMaintenanceStats>::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(collection) +
             "' was not found"});
  }
  auto compacted_logical =
      compacted_logical_size(found->second.config, active_records);
  if (!compacted_logical) {
    return Result<StorageMaintenanceStats>::failure(
        compacted_logical.error());
  }
  auto compacted_physical =
      physical_size_for_logical(compacted_logical.value());
  if (!compacted_physical) {
    return Result<StorageMaintenanceStats>::failure(
        compacted_physical.error());
  }
  const std::uint64_t current_physical =
      static_cast<std::uint64_t>(
          found->second.records->page_count()) *
      kPageSize;
  return Result<StorageMaintenanceStats>::success({
      .primary_logical_bytes = found->second.records->size(),
      .primary_physical_bytes = current_physical,
      .compacted_logical_bytes = compacted_logical.value(),
      .compacted_physical_bytes = compacted_physical.value(),
      .reclaimable_physical_bytes =
          current_physical > compacted_physical.value()
              ? current_physical - compacted_physical.value()
              : 0,
  });
}

Result<StorageCompactionResult> StorageEngine::compact_collection(
    std::string_view collection,
    std::span<const Record> active_records,
    const Collection& compacted_collection) {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Result<StorageCompactionResult>::failure(
        storage_error("storage engine is closed"));
  }
  if (failed_) {
    return Result<StorageCompactionResult>::failure(
        storage_error(
            "storage engine requires restart after a write failure"));
  }
  const auto found = collections_.find(std::string(collection));
  if (found == collections_.end()) {
    return Result<StorageCompactionResult>::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(collection) +
             "' was not found"});
  }
  CollectionState& state = found->second;
  if (state.config != compacted_collection.config()) {
    return Result<StorageCompactionResult>::failure(
        {ErrorCode::kInternalError,
         "storage and compacted collection configurations differ"});
  }
  if (active_records.size() != compacted_collection.active_size() ||
      active_records.size() != compacted_collection.allocated_size()) {
    return Result<StorageCompactionResult>::failure(
        {ErrorCode::kInvalidArgument,
         "compacted collection must contain only the supplied active records"});
  }
  if (active_records.size() >
      static_cast<std::size_t>(
          std::numeric_limits<std::uint64_t>::max() - 1U) ||
      state.next_lsn == std::numeric_limits<std::uint64_t>::max()) {
    return Result<StorageCompactionResult>::failure(
        storage_error("compaction counters are exhausted"));
  }
  const auto rebuilt_records = compacted_collection.active_records();
  for (std::size_t index = 0; index < active_records.size(); ++index) {
    const auto& expected = active_records[index];
    const auto& rebuilt = rebuilt_records[index];
    if (expected.deleted || rebuilt.deleted ||
        rebuilt.internal_id.value != index ||
        expected.external_id != rebuilt.external_id ||
        expected.vector != rebuilt.vector ||
        expected.metadata != rebuilt.metadata ||
        expected.created_at != rebuilt.created_at) {
      return Result<StorageCompactionResult>::failure(
          {ErrorCode::kInvalidArgument,
           "compacted collection does not match the supplied active records"});
    }
  }

  auto compacted_logical =
      compacted_logical_size(state.config, active_records);
  if (!compacted_logical) {
    return Result<StorageCompactionResult>::failure(
        compacted_logical.error());
  }
  auto compacted_physical =
      physical_size_for_logical(compacted_logical.value());
  if (!compacted_physical) {
    return Result<StorageCompactionResult>::failure(
        compacted_physical.error());
  }
  const std::uint64_t bytes_before =
      static_cast<std::uint64_t>(state.records->page_count()) *
      kPageSize;

  const auto recovery_status =
      recover_compaction_directories(data_directory_);
  if (!recovery_status) {
    return Result<StorageCompactionResult>::failure(
        recovery_status.error());
  }

  const std::string name(collection);
  const auto final = data_directory_ / name;
  const auto building =
      data_directory_ /
      (std::string(kCompactionBuildingPrefix) + name);
  const auto ready =
      data_directory_ /
      (std::string(kCompactionReadyPrefix) + name);
  const auto backup =
      data_directory_ /
      (std::string(kCompactionBackupPrefix) + name);
  std::error_code error;
  std::filesystem::create_directory(building, error);
  if (error) {
    return Result<StorageCompactionResult>::failure(
        storage_error(
            "failed to create the compaction building directory"));
  }

  auto manifest =
      read_small_file(final / kManifestFilename, kMaxManifestBytes);
  if (!manifest) {
    return Result<StorageCompactionResult>::failure(manifest.error());
  }
  auto write_status =
      write_new_file(building / kManifestFilename, manifest.value());
  if (!write_status) {
    return Result<StorageCompactionResult>::failure(
        write_status.error());
  }

  auto records = PagedFile::open(
      building / kRecordsFilename, kDefaultBufferPoolCapacity,
      PageFileMode::kCreateNew);
  if (!records) {
    return Result<StorageCompactionResult>::failure(records.error());
  }
  const auto file_header = encode_records_file_header();
  auto append_status = records.value()->append(file_header);
  if (!append_status) {
    return Result<StorageCompactionResult>::failure(
        append_status.error());
  }
  std::uint64_t sequence = 1;
  for (const auto& record : active_records) {
    auto frame = encode_mutation_frame(
        {
            .type = MutationType::kInsert,
            .external_id = record.external_id,
            .vector = record.vector,
            .sequence = sequence,
            .created_at = record.created_at,
            .metadata = record.metadata,
        },
        state.config);
    if (!frame) {
      return Result<StorageCompactionResult>::failure(frame.error());
    }
    append_status = records.value()->append(frame.value());
    if (!append_status) {
      return Result<StorageCompactionResult>::failure(
          append_status.error());
    }
    ++sequence;
  }
  const auto records_flush = records.value()->flush();
  if (!records_flush) {
    return Result<StorageCompactionResult>::failure(
        records_flush.error());
  }
  records.value().reset();

  const std::uint64_t compacted_sequence =
      static_cast<std::uint64_t>(active_records.size());
  auto wal_contents =
      encode_checkpoint_wal(compacted_sequence, state.next_lsn);
  if (!wal_contents) {
    return Result<StorageCompactionResult>::failure(
        wal_contents.error());
  }
  write_status = write_new_file(
      building / std::string(kWalFilename), wal_contents.value());
  if (!write_status) {
    return Result<StorageCompactionResult>::failure(
        write_status.error());
  }
  if (state.config.index.type == index::IndexType::kHnsw) {
    auto snapshot =
        compacted_collection.serialize_index(compacted_sequence);
    if (!snapshot) {
      return Result<StorageCompactionResult>::failure(snapshot.error());
    }
    write_status = write_new_file(
        building / std::string(kIndexSnapshotFilename),
        snapshot.value());
    if (!write_status) {
      return Result<StorageCompactionResult>::failure(
          write_status.error());
    }
  }
  const auto building_sync = sync_directory(building);
  if (!building_sync) {
    return Result<StorageCompactionResult>::failure(
        building_sync.error());
  }
  std::filesystem::rename(building, ready, error);
  if (error) {
    return Result<StorageCompactionResult>::failure(
        storage_error(
            "failed to mark the compacted collection ready"));
  }
  const auto ready_sync = sync_directory(data_directory_);
  if (!ready_sync) {
    return Result<StorageCompactionResult>::failure(
        ready_sync.error());
  }

  state.records.reset();
  std::filesystem::rename(final, backup, error);
  if (error) {
    auto reopened = PagedFile::open(
        final / kRecordsFilename, kDefaultBufferPoolCapacity,
        PageFileMode::kOpenExisting);
    if (reopened) {
      state.records = std::move(reopened).value();
    } else {
      failed_ = true;
      allow_clean_close_ = false;
    }
    return Result<StorageCompactionResult>::failure(
        storage_error(
            "failed to preserve the collection before compaction"));
  }
  const auto backup_sync = sync_directory(data_directory_);
  if (!backup_sync) {
    failed_ = true;
    allow_clean_close_ = false;
    return Result<StorageCompactionResult>::failure(
        backup_sync.error());
  }
  std::filesystem::rename(ready, final, error);
  if (error) {
    failed_ = true;
    allow_clean_close_ = false;
    return Result<StorageCompactionResult>::failure(
        storage_error(
            "failed to publish the compacted collection"));
  }
  const auto final_sync = sync_directory(data_directory_);
  if (!final_sync) {
    failed_ = true;
    allow_clean_close_ = false;
    return Result<StorageCompactionResult>::failure(
        final_sync.error());
  }
  auto published = PagedFile::open(
      final / kRecordsFilename, kDefaultBufferPoolCapacity,
      PageFileMode::kOpenExisting);
  if (!published) {
    failed_ = true;
    allow_clean_close_ = false;
    return Result<StorageCompactionResult>::failure(
        published.error());
  }
  state.records = std::move(published).value();
  state.next_sequence = compacted_sequence + 1U;
  ++state.next_lsn;

  std::filesystem::remove_all(backup, error);
  if (!error) {
    static_cast<void>(sync_directory(data_directory_));
  }
  const std::uint64_t bytes_after =
      static_cast<std::uint64_t>(state.records->page_count()) *
      kPageSize;
  return Result<StorageCompactionResult>::success({
      .primary_bytes_before = bytes_before,
      .primary_bytes_after = bytes_after,
      .primary_bytes_reclaimed =
          bytes_before > bytes_after ? bytes_before - bytes_after : 0,
  });
}

Status StorageEngine::create_collection(const CollectionConfig& config) {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::failure(storage_error("storage engine is closed"));
  }
  if (failed_) {
    return Status::failure(
        storage_error("storage engine requires restart after a write failure"));
  }
  if (collections_.contains(config.name)) {
    return Status::failure(
        {ErrorCode::kCollectionAlreadyExists,
         "collection '" + config.name + "' already exists"});
  }
  auto validated = Collection::create(config);
  if (!validated) {
    return Status::failure(validated.error());
  }

  const auto final_directory = data_directory_ / config.name;
  const auto temporary_directory = data_directory_ / (".creating-" + config.name);
  std::error_code error;
  if (std::filesystem::exists(final_directory, error)) {
    return Status::failure(
        {ErrorCode::kCollectionAlreadyExists,
         "collection '" + config.name + "' already exists"});
  }
  std::filesystem::remove_all(temporary_directory, error);
  if (error) {
    return Status::failure(storage_error("failed to clean a collection creation directory"));
  }
  std::filesystem::create_directory(temporary_directory, error);
  if (error) {
    return Status::failure(storage_error("failed to create a collection directory"));
  }

  const std::string manifest = manifest_json(config).dump(2) + '\n';
  const auto manifest_status =
      write_text_file(temporary_directory / kManifestFilename, manifest);
  if (!manifest_status) {
    std::filesystem::remove_all(temporary_directory, error);
    return manifest_status;
  }
  auto records = PagedFile::open(
      temporary_directory / kRecordsFilename,
      kDefaultBufferPoolCapacity, PageFileMode::kCreateNew);
  if (!records) {
    std::filesystem::remove_all(temporary_directory, error);
    return Status::failure(records.error());
  }
  const auto file_header = encode_records_file_header();
  const auto records_append_status =
      records.value()->append(file_header);
  if (!records_append_status) {
    records.value().reset();
    std::filesystem::remove_all(temporary_directory, error);
    return records_append_status;
  }
  const auto records_flush_status = records.value()->flush();
  if (!records_flush_status) {
    records.value().reset();
    std::filesystem::remove_all(temporary_directory, error);
    return records_flush_status;
  }
  records.value().reset();
  auto wal_contents = encode_checkpoint_wal(0, 1);
  if (!wal_contents) {
    std::filesystem::remove_all(temporary_directory, error);
    return Status::failure(wal_contents.error());
  }
  const auto wal_status = write_new_file(
      temporary_directory / std::string(kWalFilename),
      wal_contents.value());
  if (!wal_status) {
    std::filesystem::remove_all(temporary_directory, error);
    return wal_status;
  }
  const auto temporary_sync = sync_directory(temporary_directory);
  if (!temporary_sync) {
    std::filesystem::remove_all(temporary_directory, error);
    return temporary_sync;
  }
  std::filesystem::rename(temporary_directory, final_directory, error);
  if (error) {
    std::filesystem::remove_all(temporary_directory, error);
    return Status::failure(storage_error("failed to publish a collection directory"));
  }
  const auto root_sync = sync_directory(data_directory_);
  if (!root_sync) {
    return root_sync;
  }

  auto published_records = PagedFile::open(
      final_directory / kRecordsFilename,
      kDefaultBufferPoolCapacity, PageFileMode::kOpenExisting);
  if (!published_records) {
    return Status::failure(published_records.error());
  }
  collections_.emplace(
      config.name, CollectionState{
                       .config = config,
                       .next_sequence = 1,
                       .next_lsn = 2,
                       .records = std::move(published_records).value(),
                   });
  return Status::success();
}

Status StorageEngine::delete_collection(std::string_view name) {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::failure(storage_error("storage engine is closed"));
  }
  if (failed_) {
    return Status::failure(
        storage_error("storage engine requires restart after a write failure"));
  }
  const auto iterator = collections_.find(std::string(name));
  if (iterator == collections_.end()) {
    return Status::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(name) + "' was not found"});
  }

  const auto final_directory = data_directory_ / std::string(name);
  const auto deleted_directory = data_directory_ / (".deleted-" + std::string(name));
  std::error_code error;
  std::filesystem::remove_all(deleted_directory, error);
  if (error) {
    return Status::failure(storage_error("failed to clean a collection deletion directory"));
  }
  std::filesystem::rename(final_directory, deleted_directory, error);
  if (error) {
    return Status::failure(storage_error("failed to remove the collection directory"));
  }
  const auto root_sync = sync_directory(data_directory_);
  if (!root_sync) {
    return root_sync;
  }
  collections_.erase(iterator);
  std::filesystem::remove_all(deleted_directory, error);
  return Status::success();
}

Status StorageEngine::append_insert(std::string_view collection,
                                    const ExternalId& external_id,
                                    std::span<const float> vector,
                                    const Metadata& metadata,
                                    std::chrono::system_clock::time_point created_at) {
  Mutation mutation{
      .type = MutationType::kInsert,
      .external_id = external_id,
      .vector = std::vector<float>(vector.begin(), vector.end()),
      .sequence = 0,
      .created_at = created_at,
      .metadata = metadata,
  };
  return append_mutation(collection, std::move(mutation));
}

Status StorageEngine::append_delete(std::string_view collection,
                                    const ExternalId& external_id) {
  Mutation mutation{
      .type = MutationType::kDelete,
      .external_id = external_id,
      .vector = {},
      .sequence = 0,
      .created_at = {},
      .metadata = {},
  };
  return append_mutation(collection, std::move(mutation));
}

Status StorageEngine::save_index_snapshot(
    std::string_view collection,
    const Collection& in_memory_collection) {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::failure(storage_error("storage engine is closed"));
  }
  if (failed_) {
    return Status::failure(
        storage_error("storage engine requires restart after a write failure"));
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Status::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(collection) + "' was not found"});
  }
  if (iterator->second.config != in_memory_collection.config()) {
    return Status::failure(
        {ErrorCode::kInternalError,
         "storage and in-memory collection configurations differ"});
  }
  if (iterator->second.config.index.type != index::IndexType::kHnsw) {
    return Status::success();
  }

  const std::uint64_t final_sequence =
      iterator->second.next_sequence - 1U;
  auto snapshot = in_memory_collection.serialize_index(final_sequence);
  if (!snapshot) {
    return Status::failure(snapshot.error());
  }
  const auto directory = data_directory_ / iterator->first;
  const auto temporary =
      directory / std::string(kIndexSnapshotTemporaryFilename);
  const auto final = directory / std::string(kIndexSnapshotFilename);
  std::error_code error;
  std::filesystem::remove(temporary, error);
  if (error) {
    return Status::failure(
        storage_error("failed to clean the temporary index snapshot"));
  }
  const auto write_status = write_new_file(temporary, snapshot.value());
  if (!write_status) {
    std::filesystem::remove(temporary, error);
    return write_status;
  }
  std::filesystem::rename(temporary, final, error);
  if (error) {
    std::filesystem::remove(temporary, error);
    return Status::failure(
        storage_error("failed to publish the HNSW snapshot"));
  }
  return sync_directory(directory);
}

Status StorageEngine::append_mutation(std::string_view collection, Mutation mutation) {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::failure(storage_error("storage engine is closed"));
  }
  if (failed_) {
    return Status::failure(
        storage_error("storage engine requires restart after a write failure"));
  }
  const auto iterator = collections_.find(std::string(collection));
  if (iterator == collections_.end()) {
    return Status::failure(
        {ErrorCode::kCollectionNotFound,
         "collection '" + std::string(collection) + "' was not found"});
  }
  CollectionState& state = iterator->second;
  if (state.next_sequence ==
          std::numeric_limits<std::uint64_t>::max() ||
      state.next_lsn >=
          std::numeric_limits<std::uint64_t>::max() - 1U) {
    return Status::failure(
        storage_error("WAL counters are exhausted"));
  }
  mutation.sequence = state.next_sequence;
  auto frame = encode_mutation_frame(mutation, iterator->second.config);
  if (!frame) {
    return Status::failure(frame.error());
  }

  const wal::LogRecordType wal_type =
      mutation.type == MutationType::kInsert
          ? wal::LogRecordType::kInsert
          : wal::LogRecordType::kDelete;
  auto wal_mutation = wal::encode_log_record({
      .type = wal_type,
      .lsn = state.next_lsn,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = frame.value(),
  });
  if (!wal_mutation) {
    return Status::failure(wal_mutation.error());
  }
  auto wal_commit = wal::encode_log_record({
      .type = wal::LogRecordType::kCommit,
      .lsn = state.next_lsn + 1U,
      .transaction_id = mutation.sequence,
      .mutation_sequence = mutation.sequence,
      .payload = {},
  });
  if (!wal_commit) {
    return Status::failure(wal_commit.error());
  }
  std::vector<std::byte> wal_transaction;
  wal_transaction.reserve(wal_mutation.value().size() +
                          wal_commit.value().size());
  wal_transaction.insert(wal_transaction.end(),
                         wal_mutation.value().begin(),
                         wal_mutation.value().end());
  wal_transaction.insert(wal_transaction.end(),
                         wal_commit.value().begin(),
                         wal_commit.value().end());

  const auto directory = data_directory_ / iterator->first;
  const auto wal_status = append_file(
      directory / std::string(kWalFilename), wal_transaction);
  if (!wal_status) {
    failed_ = true;
    allow_clean_close_ = false;
    return wal_status;
  }
  const auto primary_status = state.records->append(frame.value());
  if (!primary_status) {
    failed_ = true;
    allow_clean_close_ = false;
    return primary_status;
  }
  const auto primary_flush_status = state.records->flush();
  if (!primary_flush_status) {
    failed_ = true;
    allow_clean_close_ = false;
    return primary_flush_status;
  }
  ++state.next_sequence;
  state.next_lsn += 2U;
  return Status::success();
}

Status StorageEngine::checkpoint_wal_locked(
    std::string_view collection, CollectionState& state) {
  if (state.next_lsn == std::numeric_limits<std::uint64_t>::max()) {
    return Status::failure(storage_error("WAL LSN is exhausted"));
  }
  const auto checkpoint_status = publish_wal_checkpoint(
      data_directory_ / std::string(collection),
      state.next_sequence - 1U, state.next_lsn);
  if (!checkpoint_status) {
    failed_ = true;
    allow_clean_close_ = false;
    return checkpoint_status;
  }
  ++state.next_lsn;
  return Status::success();
}

Status StorageEngine::flush_locked() {
  if (failed_) {
    return Status::failure(
        storage_error("storage engine requires restart after a write failure"));
  }
  for (auto& [name, state] : collections_) {
    static_cast<void>(name);
    const auto sync_status = state.records->flush();
    if (!sync_status) {
      return sync_status;
    }
  }
  for (auto& [name, state] : collections_) {
    const auto checkpoint_status = checkpoint_wal_locked(name, state);
    if (!checkpoint_status) {
      return checkpoint_status;
    }
  }
  return sync_directory(data_directory_);
}

Status StorageEngine::flush() {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::failure(storage_error("storage engine is closed"));
  }
  return flush_locked();
}

Status StorageEngine::close() {
  std::scoped_lock lock(mutex_);
  if (closed_) {
    return Status::success();
  }
  const auto flush_status = flush_locked();
  if (!flush_status) {
    allow_clean_close_ = false;
    return flush_status;
  }

  const auto temporary_marker = data_directory_ / kCleanMarkerTemporaryFilename;
  const auto marker = data_directory_ / kCleanMarkerFilename;
  std::error_code error;
  std::filesystem::remove(temporary_marker, error);
  if (error) {
    allow_clean_close_ = false;
    return Status::failure(storage_error("failed to clean the shutdown marker"));
  }
  constexpr std::string_view kMarkerContents = "clean\n";
  const auto marker_status = write_text_file(temporary_marker, kMarkerContents);
  if (!marker_status) {
    allow_clean_close_ = false;
    return marker_status;
  }
  std::filesystem::rename(temporary_marker, marker, error);
  if (error) {
    allow_clean_close_ = false;
    return Status::failure(storage_error("failed to publish the shutdown marker"));
  }
  const auto root_sync = sync_directory(data_directory_);
  if (!root_sync) {
    allow_clean_close_ = false;
    return root_sync;
  }
  closed_ = true;
  return Status::success();
}

}  // namespace rune::storage
