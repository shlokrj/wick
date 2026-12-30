#include "wick/api/http_server.hpp"

#include "metadata_json.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/metadata.hpp"
#include "wick/record.hpp"
#include "wick/result.hpp"
#include "wick/service/wick_service.hpp"
#include "wick/types.hpp"
#include "wick/vector/distance.hpp"
#include "wick/version.hpp"

namespace wick::api {
namespace {

using Json = nlohmann::json;

constexpr std::string_view kJsonContentType = "application/json";

void respond_json(httplib::Response& response, int status, const Json& body) {
  response.status = status;
  response.set_content(body.dump(), std::string(kJsonContentType));
}

void respond_error(httplib::Response& response, int status, std::string_view code,
                   std::string_view message) {
  respond_json(response, status,
               {{"error", {{"code", std::string(code)}, {"message", std::string(message)}}}});
}

int status_for_error(ErrorCode code) {
  switch (code) {
    case ErrorCode::kCollectionNotFound:
    case ErrorCode::kRecordNotFound:
      return httplib::StatusCode::NotFound_404;
    case ErrorCode::kCollectionAlreadyExists:
    case ErrorCode::kDuplicateId:
      return httplib::StatusCode::Conflict_409;
    case ErrorCode::kInvalidArgument:
    case ErrorCode::kDimensionMismatch:
    case ErrorCode::kNonFiniteVector:
    case ErrorCode::kZeroNormVector:
    case ErrorCode::kInvalidTopK:
    case ErrorCode::kInvalidMetadata:
    case ErrorCode::kInvalidFilter:
      return httplib::StatusCode::UnprocessableContent_422;
    case ErrorCode::kStorageError:
    case ErrorCode::kCorruptionDetected:
    case ErrorCode::kInternalError:
      return httplib::StatusCode::InternalServerError_500;
  }

  return httplib::StatusCode::InternalServerError_500;
}

void respond_error(httplib::Response& response, const Error& error) {
  respond_error(response, status_for_error(error.code), to_string(error.code), error.message);
}

std::optional<Json> parse_object(const httplib::Request& request, httplib::Response& response) {
  Json body = Json::parse(request.body, nullptr, false);
  if (body.is_discarded()) {
    respond_error(response, httplib::StatusCode::BadRequest_400, "INVALID_JSON",
                  "request body is not valid JSON");
    return std::nullopt;
  }
  if (!body.is_object()) {
    respond_error(response, httplib::StatusCode::UnprocessableContent_422, "INVALID_ARGUMENT",
                  "request body must be a JSON object");
    return std::nullopt;
  }
  return body;
}

Status reject_unknown_fields(const Json& object,
                             std::span<const std::string_view> allowed_fields) {
  for (const auto& [key, value] : object.items()) {
    static_cast<void>(value);
    bool allowed = false;
    for (const auto field : allowed_fields) {
      if (key == field) {
        allowed = true;
        break;
      }
    }
    if (!allowed) {
      return Status::failure(
          {ErrorCode::kInvalidArgument, "unknown request field '" + key + "'"});
    }
  }
  return Status::success();
}

Result<std::string> required_string(const Json& object, std::string_view field) {
  const auto iterator = object.find(std::string(field));
  if (iterator == object.end()) {
    return Result<std::string>::failure(
        {ErrorCode::kInvalidArgument, "missing required field '" + std::string(field) + "'"});
  }
  if (!iterator->is_string()) {
    return Result<std::string>::failure(
        {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' must be a string"});
  }
  return Result<std::string>::success(iterator->get<std::string>());
}

Result<std::size_t> required_size(const Json& object, std::string_view field) {
  const auto iterator = object.find(std::string(field));
  if (iterator == object.end()) {
    return Result<std::size_t>::failure(
        {ErrorCode::kInvalidArgument, "missing required field '" + std::string(field) + "'"});
  }
  if (!iterator->is_number_integer() && !iterator->is_number_unsigned()) {
    return Result<std::size_t>::failure(
        {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' must be an integer"});
  }
  if (iterator->is_number_integer() && iterator->get<std::int64_t>() < 0) {
    return Result<std::size_t>::failure(
        {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' must not be negative"});
  }

  try {
    const auto value = iterator->get<std::uint64_t>();
    if (value > std::numeric_limits<std::size_t>::max()) {
      return Result<std::size_t>::failure(
          {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' is too large"});
    }
    return Result<std::size_t>::success(static_cast<std::size_t>(value));
  } catch (const Json::exception&) {
    return Result<std::size_t>::failure(
        {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' is out of range"});
  }
}

Result<bool> optional_bool(const Json& object, std::string_view field, bool default_value) {
  const auto iterator = object.find(std::string(field));
  if (iterator == object.end()) {
    return Result<bool>::success(default_value);
  }
  if (!iterator->is_boolean()) {
    return Result<bool>::failure(
        {ErrorCode::kInvalidArgument, "field '" + std::string(field) + "' must be a boolean"});
  }
  return Result<bool>::success(iterator->get<bool>());
}

Result<std::vector<float>> required_vector(const Json& object) {
  const auto iterator = object.find("vector");
  if (iterator == object.end()) {
    return Result<std::vector<float>>::failure(
        {ErrorCode::kInvalidArgument, "missing required field 'vector'"});
  }
  if (!iterator->is_array()) {
    return Result<std::vector<float>>::failure(
        {ErrorCode::kInvalidArgument, "field 'vector' must be an array"});
  }

  std::vector<float> vector;
  vector.reserve(iterator->size());
  for (std::size_t index = 0; index < iterator->size(); ++index) {
    const Json& element = (*iterator)[index];
    if (!element.is_number()) {
      return Result<std::vector<float>>::failure(
          {ErrorCode::kInvalidArgument,
           "vector element at index " + std::to_string(index) + " must be a number"});
    }

    try {
      const double value = element.get<double>();
      constexpr double kMaxFloat = static_cast<double>(std::numeric_limits<float>::max());
      if (!std::isfinite(value) || value > kMaxFloat || value < -kMaxFloat) {
        return Result<std::vector<float>>::failure(
            {ErrorCode::kNonFiniteVector,
             "vector element at index " + std::to_string(index) +
                 " must be a finite float32 value"});
      }
      vector.push_back(static_cast<float>(value));
    } catch (const Json::exception&) {
      return Result<std::vector<float>>::failure(
          {ErrorCode::kInvalidArgument,
           "vector element at index " + std::to_string(index) + " is out of range"});
    }
  }

  return Result<std::vector<float>>::success(std::move(vector));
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
      {ErrorCode::kInvalidArgument,
       "distance_metric must be one of: cosine, euclidean, dot_product"});
}

Result<index::IndexConfig> parse_index_config(const Json& object) {
  const auto iterator = object.find("index");
  if (iterator == object.end()) {
    return Result<index::IndexConfig>::success({});
  }
  if (!iterator->is_object()) {
    return Result<index::IndexConfig>::failure(
        {ErrorCode::kInvalidArgument, "field 'index' must be an object"});
  }
  const auto type = required_string(*iterator, "type");
  if (!type) {
    return Result<index::IndexConfig>::failure(type.error());
  }
  if (type.value() == "exact") {
    constexpr std::array<std::string_view, 1> kAllowedExactFields{"type"};
    const auto fields_status =
        reject_unknown_fields(*iterator, kAllowedExactFields);
    if (!fields_status) {
      return Result<index::IndexConfig>::failure(fields_status.error());
    }
    return Result<index::IndexConfig>::success({});
  }
  if (type.value() != "hnsw") {
    return Result<index::IndexConfig>::failure(
        {ErrorCode::kInvalidArgument,
         "index type must be one of: exact, hnsw"});
  }

  constexpr std::array<std::string_view, 5> kAllowedHnswFields{
      "type", "m", "ef_construction", "ef_search", "seed"};
  const auto fields_status =
      reject_unknown_fields(*iterator, kAllowedHnswFields);
  if (!fields_status) {
    return Result<index::IndexConfig>::failure(fields_status.error());
  }

  index::HnswConfig hnsw;
  const auto parse_optional = [&](std::string_view field,
                                  std::size_t& destination) -> Status {
    if (!iterator->contains(std::string(field))) {
      return Status::success();
    }
    auto value = required_size(*iterator, field);
    if (!value) {
      return Status::failure(value.error());
    }
    destination = value.value();
    return Status::success();
  };
  for (const auto& [field, destination] :
       std::array<std::pair<std::string_view, std::size_t*>, 3>{
           std::pair{"m", &hnsw.m},
           std::pair{"ef_construction", &hnsw.ef_construction},
           std::pair{"ef_search", &hnsw.ef_search}}) {
    const auto status = parse_optional(field, *destination);
    if (!status) {
      return Result<index::IndexConfig>::failure(status.error());
    }
  }
  if (iterator->contains("seed")) {
    auto seed = required_size(*iterator, "seed");
    if (!seed) {
      return Result<index::IndexConfig>::failure(seed.error());
    }
    hnsw.seed = static_cast<std::uint64_t>(seed.value());
  }

  index::IndexConfig config{
      .type = index::IndexType::kHnsw,
      .hnsw = hnsw,
  };
  const auto status = index::validate_config(config);
  if (!status) {
    return Result<index::IndexConfig>::failure(status.error());
  }
  return Result<index::IndexConfig>::success(config);
}

Result<CollectionConfig> parse_collection_config(const Json& body) {
  constexpr std::array<std::string_view, 4> kAllowedFields{
      "name", "dimensions", "distance_metric", "index"};
  const auto fields_status = reject_unknown_fields(body, kAllowedFields);
  if (!fields_status) {
    return Result<CollectionConfig>::failure(fields_status.error());
  }

  auto name = required_string(body, "name");
  if (!name) {
    return Result<CollectionConfig>::failure(name.error());
  }
  const auto dimensions = required_size(body, "dimensions");
  if (!dimensions) {
    return Result<CollectionConfig>::failure(dimensions.error());
  }
  const auto metric_name = required_string(body, "distance_metric");
  if (!metric_name) {
    return Result<CollectionConfig>::failure(metric_name.error());
  }
  const auto metric = parse_metric(metric_name.value());
  if (!metric) {
    return Result<CollectionConfig>::failure(metric.error());
  }
  auto index_config = parse_index_config(body);
  if (!index_config) {
    return Result<CollectionConfig>::failure(index_config.error());
  }

  return Result<CollectionConfig>::success({
      .name = std::move(name).value(),
      .dimensions = dimensions.value(),
      .metric = metric.value(),
      .index = std::move(index_config).value(),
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

Json collection_json(const CollectionInfo& collection) {
  return {
      {"name", collection.config.name},
      {"dimensions", collection.config.dimensions},
      {"distance_metric", vector::to_string(collection.config.metric)},
      {"index", index_json(collection.config.index)},
      {"active_records", collection.active_records},
      {"allocated_records", collection.allocated_records},
      {"tombstone_records", collection.tombstone_records},
      {"tombstone_ratio", collection.tombstone_ratio},
      {"index_recovery", to_string(collection.index_recovery)},
  };
}

Json record_json(const Record& record) {
  const auto created_at = std::chrono::duration_cast<std::chrono::milliseconds>(
                              record.created_at.time_since_epoch())
                              .count();
  return {
      {"id", record.external_id},
      {"internal_id", record.internal_id.value},
      {"vector", record.vector},
      {"metadata", metadata_json(record.metadata)},
      {"created_at_unix_ms", created_at},
  };
}

struct InsertInput {
  std::string id;
  std::vector<float> vector;
  Metadata metadata;
};

Result<InsertInput> parse_insert_input(const Json& body) {
  if (!body.is_object()) {
    return Result<InsertInput>::failure(
        {ErrorCode::kInvalidArgument, "record must be a JSON object"});
  }
  constexpr std::array<std::string_view, 3> kAllowedFields{
      "id", "vector", "metadata"};
  const auto fields_status = reject_unknown_fields(body, kAllowedFields);
  if (!fields_status) {
    return Result<InsertInput>::failure(fields_status.error());
  }
  auto id = required_string(body, "id");
  if (!id) {
    return Result<InsertInput>::failure(id.error());
  }
  auto vector = required_vector(body);
  if (!vector) {
    return Result<InsertInput>::failure(vector.error());
  }
  Metadata metadata;
  if (const auto iterator = body.find("metadata"); iterator != body.end()) {
    auto parsed_metadata = parse_metadata_json(*iterator);
    if (!parsed_metadata) {
      return Result<InsertInput>::failure(parsed_metadata.error());
    }
    metadata = std::move(parsed_metadata).value();
  }
  return Result<InsertInput>::success({
      .id = std::move(id).value(),
      .vector = std::move(vector).value(),
      .metadata = std::move(metadata),
  });
}

void create_collection(WickService& service, const httplib::Request& request,
                       httplib::Response& response) {
  auto body = parse_object(request, response);
  if (!body) {
    return;
  }
  auto config = parse_collection_config(*body);
  if (!config) {
    respond_error(response, config.error());
    return;
  }
  const auto created = service.create_collection(std::move(config).value());
  if (!created) {
    respond_error(response, created.error());
    return;
  }
  respond_json(response, httplib::StatusCode::Created_201,
               {{"collection", collection_json(created.value())}});
}

void list_collections(const WickService& service, httplib::Response& response) {
  Json collections = Json::array();
  for (const auto& collection : service.list_collections()) {
    collections.push_back(collection_json(collection));
  }
  respond_json(response, httplib::StatusCode::OK_200,
               {{"collections", std::move(collections)}});
}

void get_collection(const WickService& service, std::string_view name,
                    httplib::Response& response) {
  const auto collection = service.get_collection(name);
  if (!collection) {
    respond_error(response, collection.error());
    return;
  }
  respond_json(response, httplib::StatusCode::OK_200,
               {{"collection", collection_json(collection.value())}});
}

void delete_collection(WickService& service, std::string_view name,
                       httplib::Response& response) {
  const auto deleted = service.delete_collection(name);
  if (!deleted) {
    respond_error(response, deleted.error());
    return;
  }
  response.status = httplib::StatusCode::NoContent_204;
}

void insert_record(WickService& service, std::string_view collection,
                   const httplib::Request& request, httplib::Response& response) {
  auto body = parse_object(request, response);
  if (!body) {
    return;
  }
  auto input = parse_insert_input(*body);
  if (!input) {
    respond_error(response, input.error());
    return;
  }
  auto record = std::move(input).value();
  const std::string id = record.id;
  const auto inserted = service.insert(
      collection, std::move(record.id), std::move(record.vector),
      std::move(record.metadata));
  if (!inserted) {
    respond_error(response, inserted.error());
    return;
  }
  respond_json(response, httplib::StatusCode::Created_201,
               {{"id", id}, {"internal_id", inserted.value().value}});
}

void insert_batch(WickService& service, std::string_view collection,
                  const httplib::Request& request,
                  httplib::Response& response) {
  auto body = parse_object(request, response);
  if (!body) {
    return;
  }
  constexpr std::array<std::string_view, 1> kAllowedFields{"records"};
  const auto fields_status = reject_unknown_fields(*body, kAllowedFields);
  if (!fields_status) {
    respond_error(response, fields_status.error());
    return;
  }
  const auto records = body->find("records");
  if (records == body->end() || !records->is_array()) {
    respond_error(
        response,
        {ErrorCode::kInvalidArgument, "field 'records' must be an array"});
    return;
  }
  if (records->empty() || records->size() > kMaxApiBatchRecords) {
    respond_error(
        response,
        {ErrorCode::kInvalidArgument,
         "records must contain between 1 and " +
             std::to_string(kMaxApiBatchRecords) + " items"});
    return;
  }

  std::vector<InsertInput> inputs;
  inputs.reserve(records->size());
  std::unordered_set<std::string> ids;
  ids.reserve(records->size());
  for (std::size_t index = 0; index < records->size(); ++index) {
    auto input = parse_insert_input((*records)[index]);
    if (!input) {
      auto error = input.error();
      error.message =
          "record at index " + std::to_string(index) + ": " + error.message;
      respond_error(response, error);
      return;
    }
    if (!ids.insert(input.value().id).second) {
      respond_error(
          response,
          {ErrorCode::kInvalidArgument,
           "record IDs must be unique within a batch"});
      return;
    }
    inputs.push_back(std::move(input).value());
  }

  Json inserted_records = Json::array();
  for (auto& input : inputs) {
    const std::string id = input.id;
    const auto inserted =
        service.insert(collection, std::move(input.id),
                       std::move(input.vector), std::move(input.metadata));
    if (!inserted) {
      respond_json(
          response, status_for_error(inserted.error().code),
          {{"error",
            {{"code", to_string(inserted.error().code)},
             {"message", inserted.error().message}}},
           {"inserted", std::move(inserted_records)}});
      return;
    }
    inserted_records.push_back(
        {{"id", id}, {"internal_id", inserted.value().value}});
  }
  respond_json(response, httplib::StatusCode::Created_201,
               {{"records", std::move(inserted_records)}});
}

void get_record(const WickService& service, std::string_view collection, std::string_view id,
                httplib::Response& response) {
  const auto record = service.get_record(collection, id);
  if (!record) {
    respond_error(response, record.error());
    return;
  }
  respond_json(response, httplib::StatusCode::OK_200, {{"record", record_json(record.value())}});
}

void delete_record(WickService& service, std::string_view collection, std::string_view id,
                   httplib::Response& response) {
  const auto deleted = service.delete_record(collection, id);
  if (!deleted) {
    respond_error(response, deleted.error());
    return;
  }
  response.status = httplib::StatusCode::NoContent_204;
}

void search(WickService& service, std::string_view collection,
            const httplib::Request& request, httplib::Response& response) {
  auto body = parse_object(request, response);
  if (!body) {
    return;
  }
  constexpr std::array<std::string_view, 7> kAllowedFields{
      "vector", "top_k", "filter", "include_vector", "include_metadata",
      "include_trace", "ef_search"};
  const auto fields_status = reject_unknown_fields(*body, kAllowedFields);
  if (!fields_status) {
    respond_error(response, fields_status.error());
    return;
  }
  auto vector = required_vector(*body);
  if (!vector) {
    respond_error(response, vector.error());
    return;
  }
  const auto top_k = required_size(*body, "top_k");
  if (!top_k) {
    respond_error(response, top_k.error());
    return;
  }
  if (top_k.value() == 0 || top_k.value() > kMaxApiTopK) {
    respond_error(response, httplib::StatusCode::UnprocessableContent_422, "INVALID_TOP_K",
                  "top_k must be between 1 and " + std::to_string(kMaxApiTopK));
    return;
  }
  const auto include_vector = optional_bool(*body, "include_vector", false);
  const auto include_metadata = optional_bool(*body, "include_metadata", false);
  if (!include_vector) {
    respond_error(response, include_vector.error());
    return;
  }
  if (!include_metadata) {
    respond_error(response, include_metadata.error());
    return;
  }
  const auto include_trace = optional_bool(*body, "include_trace", false);
  if (!include_trace) {
    respond_error(response, include_trace.error());
    return;
  }
  std::optional<FilterExpression> filter;
  if (const auto iterator = body->find("filter"); iterator != body->end()) {
    auto parsed_filter = parse_filter_json(*iterator);
    if (!parsed_filter) {
      respond_error(response, parsed_filter.error());
      return;
    }
    filter = std::move(parsed_filter).value();
  }
  index::SearchOptions search_options;
  if (body->contains("ef_search")) {
    auto ef_search = required_size(*body, "ef_search");
    if (!ef_search) {
      respond_error(response, ef_search.error());
      return;
    }
    search_options.ef_search = ef_search.value();
  }
  index::SearchTrace trace;
  if (include_trace.value()) {
    search_options.trace = &trace;
  }

  const auto started = std::chrono::steady_clock::now();
  const auto searched =
      service.search(collection, std::move(vector).value(), top_k.value(),
                     filter ? &*filter : nullptr, search_options,
                     {
                         .include_vector = include_vector.value(),
                         .include_metadata = include_metadata.value(),
                     });
  if (!searched) {
    respond_error(response, searched.error());
    return;
  }

  Json results = Json::array();
  for (const auto& result : searched.value()) {
    Json item{
        {"id", result.external_id},
        {"internal_id", result.internal_id.value},
        {"distance", result.distance},
    };
    if (include_vector.value()) {
      if (!result.vector) {
        respond_error(
            response,
            {ErrorCode::kInternalError,
             "search result is missing its requested vector snapshot"});
        return;
      }
      item["vector"] = *result.vector;
    }
    if (include_metadata.value()) {
      if (!result.metadata) {
        respond_error(
            response,
            {ErrorCode::kInternalError,
             "search result is missing its requested metadata snapshot"});
        return;
      }
      item["metadata"] = metadata_json(*result.metadata);
    }
    results.push_back(std::move(item));
  }
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started);
  Json payload{
      {"results", std::move(results)},
      {"search_time_ms", elapsed.count()},
  };
  if (include_trace.value()) {
    payload["trace"] = nullptr;
    if (trace.recorded) {
      Json steps = Json::array();
      for (const auto& step : trace.steps) {
        steps.push_back({
            {"level", step.level},
            {"internal_id", step.internal_id.value},
            {"from", step.from.value},
            {"distance", step.distance},
        });
      }
      payload["trace"] = {
          {"compared", trace.compared},
          {"truncated", trace.steps.size() < trace.compared},
          {"steps", std::move(steps)},
      };
    }
  }
  respond_json(response, httplib::StatusCode::OK_200, std::move(payload));
}

}  // namespace

class HttpServer::Impl {
 public:
  explicit Impl(WickService& service) : service_(service) {
    server_.set_payload_max_length(kMaxRequestBytes);

    server_.Get("/v1/health", [](const httplib::Request&, httplib::Response& response) {
      respond_json(response, httplib::StatusCode::OK_200,
                   {{"status", "ok"}, {"version", kVersion}});
    });
    server_.Get("/v1/status", [this](const httplib::Request&, httplib::Response& response) {
      const auto status = service_.status();
      respond_json(response, httplib::StatusCode::OK_200,
                   {
                       {"status", "ready"},
                       {"collections", status.collections},
                       {"active_records", status.active_records},
                       {"allocated_records", status.allocated_records},
                       {"tombstone_records", status.tombstone_records},
                       {"persistent", status.persistent},
                       {"previous_shutdown_clean", status.previous_shutdown_was_clean},
                       {"record_cache",
                        {
                            {"hits", status.record_cache.hits},
                            {"misses", status.record_cache.misses},
                            {"evictions", status.record_cache.evictions},
                            {"dirty_flushes",
                             status.record_cache.dirty_flushes},
                            {"hit_rate", status.record_cache.hit_rate()},
                        }},
                   });
    });
    server_.Post("/v1/flush", [this](const httplib::Request&, httplib::Response& response) {
      const auto flushed = service_.flush();
      if (!flushed) {
        respond_error(response, flushed.error());
        return;
      }
      respond_json(response, httplib::StatusCode::OK_200, {{"flushed", true}});
    });

    server_.Post("/v1/collections",
                 [this](const httplib::Request& request, httplib::Response& response) {
                   create_collection(service_, request, response);
                 });
    server_.Get("/v1/collections", [this](const httplib::Request&, httplib::Response& response) {
      list_collections(service_, response);
    });
    server_.Get("/v1/collections/:collection",
                [this](const httplib::Request& request, httplib::Response& response) {
                  get_collection(service_, request.path_params.at("collection"), response);
                });
    server_.Delete("/v1/collections/:collection",
                   [this](const httplib::Request& request, httplib::Response& response) {
                     delete_collection(service_, request.path_params.at("collection"), response);
                   });

    server_.Post("/v1/collections/:collection/records",
                 [this](const httplib::Request& request, httplib::Response& response) {
                   insert_record(service_, request.path_params.at("collection"), request, response);
                 });
    server_.Post("/v1/collections/:collection/records/batch",
                 [this](const httplib::Request& request,
                        httplib::Response& response) {
                   insert_batch(service_, request.path_params.at("collection"),
                                request, response);
                 });
    server_.Get("/v1/collections/:collection/records/:id",
                [this](const httplib::Request& request, httplib::Response& response) {
                  get_record(service_, request.path_params.at("collection"),
                             request.path_params.at("id"), response);
                });
    server_.Delete("/v1/collections/:collection/records/:id",
                   [this](const httplib::Request& request, httplib::Response& response) {
                     delete_record(service_, request.path_params.at("collection"),
                                   request.path_params.at("id"), response);
                   });
    server_.Post("/v1/collections/:collection/search",
                 [this](const httplib::Request& request, httplib::Response& response) {
                   search(service_, request.path_params.at("collection"), request, response);
                 });

    server_.set_error_handler([](const httplib::Request&, httplib::Response& response) {
      if (!response.body.empty()) {
        return;
      }
      if (response.status == httplib::StatusCode::NotFound_404) {
        respond_error(response, response.status, "ROUTE_NOT_FOUND",
                      "the requested API route was not found");
        return;
      }
      if (response.status == httplib::StatusCode::PayloadTooLarge_413) {
        respond_error(response, response.status, "PAYLOAD_TOO_LARGE",
                      "request body exceeds the configured size limit");
        return;
      }
      respond_error(response, response.status, "HTTP_ERROR", "the HTTP request failed");
    });
    server_.set_exception_handler(
        [](const httplib::Request&, httplib::Response& response, std::exception_ptr exception) {
          try {
            if (exception) {
              std::rethrow_exception(exception);
            }
          } catch (...) {
          }
          respond_error(response, httplib::StatusCode::InternalServerError_500, "INTERNAL_ERROR",
                        "an unexpected server error occurred");
        });
  }

  WickService& service_;
  httplib::Server server_;
};

HttpServer::HttpServer(WickService& service) : impl_(std::make_unique<Impl>(service)) {}

HttpServer::~HttpServer() = default;

bool HttpServer::listen(const std::string& host, int port) {
  return impl_->server_.listen(host, port);
}

bool HttpServer::bind_to_port(const std::string& host, int port) {
  return impl_->server_.bind_to_port(host, port);
}

int HttpServer::bind_to_any_port(const std::string& host) {
  return impl_->server_.bind_to_any_port(host);
}

bool HttpServer::listen_after_bind() { return impl_->server_.listen_after_bind(); }

bool HttpServer::is_running() const { return impl_->server_.is_running(); }

void HttpServer::stop() { impl_->server_.stop(); }

}  // namespace wick::api
