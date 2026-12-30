#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "wick/api/http_server.hpp"
#include "wick/service/wick_service.hpp"

namespace {

using Json = nlohmann::json;

class HttpApiTest : public testing::Test {
 protected:
  void SetUp() override {
    port_ = server_.bind_to_any_port("127.0.0.1");
    ASSERT_GT(port_, 0);
    server_thread_ =
        std::jthread([this] { static_cast<void>(server_.listen_after_bind()); });

    constexpr auto kStartupTimeout = std::chrono::seconds(2);
    const auto deadline = std::chrono::steady_clock::now() + kStartupTimeout;
    while (!server_.is_running() && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ASSERT_TRUE(server_.is_running());
  }

  void TearDown() override {
    server_.stop();
    if (server_thread_.joinable()) {
      server_thread_.join();
    }
  }

  httplib::Client client() const {
    httplib::Client client("127.0.0.1", port_);
    client.set_connection_timeout(std::chrono::seconds(2));
    client.set_read_timeout(std::chrono::seconds(2));
    client.set_write_timeout(std::chrono::seconds(2));
    return client;
  }

  static Json parse_body(const httplib::Result& response) {
    if (!response) {
      return Json();
    }
    return Json::parse(response->body);
  }

  static httplib::Result create_collection(httplib::Client& client,
                                           std::string name = "papers",
                                           std::size_t dimensions = 3,
                                           std::string metric = "cosine") {
    const Json request{
        {"name", std::move(name)},
        {"dimensions", dimensions},
        {"distance_metric", std::move(metric)},
        {"index", {{"type", "exact"}}},
    };
    return client.Post("/v1/collections", request.dump(), "application/json");
  }

  wick::WickService service_;
  wick::api::HttpServer server_{service_};
  int port_{-1};
  std::jthread server_thread_;
};

TEST_F(HttpApiTest, ReportsHealthAndAggregateStatus) {
  auto http = client();

  const auto health = http.Get("/v1/health");
  ASSERT_TRUE(health);
  EXPECT_EQ(health->status, 200);
  EXPECT_EQ(health->get_header_value("Content-Type"), "application/json");
  const Json health_body = parse_body(health);
  EXPECT_EQ(health_body["status"], "ok");
  EXPECT_EQ(health_body["version"], "0.1.0-dev");

  ASSERT_TRUE(create_collection(http));
  const auto status = http.Get("/v1/status");
  ASSERT_TRUE(status);
  EXPECT_EQ(status->status, 200);
  const Json status_body = parse_body(status);
  EXPECT_EQ(status_body["status"], "ready");
  EXPECT_EQ(status_body["collections"], 1);
  EXPECT_EQ(status_body["active_records"], 0);
  EXPECT_EQ(status_body["tombstone_records"], 0);
  EXPECT_EQ(status_body["persistent"], false);
  EXPECT_EQ(status_body["previous_shutdown_clean"], true);
  EXPECT_EQ(status_body["record_cache"]["hits"], 0);
  EXPECT_EQ(status_body["record_cache"]["misses"], 0);
  EXPECT_EQ(status_body["record_cache"]["evictions"], 0);
  EXPECT_EQ(status_body["record_cache"]["dirty_flushes"], 0);
  EXPECT_EQ(status_body["record_cache"]["hit_rate"], 0.0);

  const auto flushed = http.Post("/v1/flush");
  ASSERT_TRUE(flushed);
  EXPECT_EQ(flushed->status, 200);
  EXPECT_EQ(parse_body(flushed)["flushed"], true);
}

TEST_F(HttpApiTest, SupportsCollectionLifecycleAndConflictErrors) {
  auto http = client();

  const auto created = create_collection(http);
  ASSERT_TRUE(created);
  EXPECT_EQ(created->status, 201);
  const Json created_body = parse_body(created);
  EXPECT_EQ(created_body["collection"]["name"], "papers");
  EXPECT_EQ(created_body["collection"]["dimensions"], 3);
  EXPECT_EQ(created_body["collection"]["distance_metric"], "cosine");
  EXPECT_EQ(created_body["collection"]["index"]["type"], "exact");
  EXPECT_EQ(created_body["collection"]["index_recovery"], "not_applicable");

  const auto duplicate = create_collection(http);
  ASSERT_TRUE(duplicate);
  EXPECT_EQ(duplicate->status, 409);
  EXPECT_EQ(parse_body(duplicate)["error"]["code"], "COLLECTION_ALREADY_EXISTS");

  const auto listed = http.Get("/v1/collections");
  ASSERT_TRUE(listed);
  EXPECT_EQ(listed->status, 200);
  const Json listed_body = parse_body(listed);
  ASSERT_EQ(listed_body["collections"].size(), 1U);
  EXPECT_EQ(listed_body["collections"][0]["name"], "papers");

  const auto inspected = http.Get("/v1/collections/papers");
  ASSERT_TRUE(inspected);
  EXPECT_EQ(inspected->status, 200);
  EXPECT_EQ(parse_body(inspected)["collection"]["active_records"], 0);
  EXPECT_EQ(parse_body(inspected)["collection"]["tombstone_records"], 0);

  const auto deleted = http.Delete("/v1/collections/papers");
  ASSERT_TRUE(deleted);
  EXPECT_EQ(deleted->status, 204);
  EXPECT_TRUE(deleted->body.empty());

  const auto missing = http.Get("/v1/collections/papers");
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->status, 404);
  EXPECT_EQ(parse_body(missing)["error"]["code"], "COLLECTION_NOT_FOUND");
}

TEST_F(HttpApiTest, SupportsRecordLifecycleAndDuplicateErrors) {
  auto http = client();
  ASSERT_TRUE(create_collection(http, "points", 2, "euclidean"));
  const Json record{{"id", "point-1"}, {"vector", {1.0, 2.0}}};

  const auto inserted =
      http.Post("/v1/collections/points/records", record.dump(), "application/json");
  ASSERT_TRUE(inserted);
  EXPECT_EQ(inserted->status, 201);
  EXPECT_EQ(parse_body(inserted)["internal_id"], 0);

  const auto duplicate =
      http.Post("/v1/collections/points/records", record.dump(), "application/json");
  ASSERT_TRUE(duplicate);
  EXPECT_EQ(duplicate->status, 409);
  EXPECT_EQ(parse_body(duplicate)["error"]["code"], "DUPLICATE_ID");

  const auto retrieved = http.Get("/v1/collections/points/records/point-1");
  ASSERT_TRUE(retrieved);
  EXPECT_EQ(retrieved->status, 200);
  const Json retrieved_body = parse_body(retrieved);
  EXPECT_EQ(retrieved_body["record"]["id"], "point-1");
  EXPECT_EQ(retrieved_body["record"]["vector"], Json({1.0, 2.0}));
  EXPECT_EQ(retrieved_body["record"]["metadata"], Json::object());
  EXPECT_TRUE(retrieved_body["record"]["created_at_unix_ms"].is_number_integer());

  const auto deleted = http.Delete("/v1/collections/points/records/point-1");
  ASSERT_TRUE(deleted);
  EXPECT_EQ(deleted->status, 204);

  const auto missing = http.Get("/v1/collections/points/records/point-1");
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->status, 404);
  EXPECT_EQ(parse_body(missing)["error"]["code"], "RECORD_NOT_FOUND");
}

TEST_F(HttpApiTest, InsertsValidatedRecordBatches) {
  auto http = client();
  ASSERT_TRUE(create_collection(http, "points", 2, "euclidean"));
  const Json request{
      {"records",
       {
           {{"id", "point-1"},
            {"vector", {1.0, 2.0}},
            {"metadata", {{"group", "one"}}}},
           {{"id", "point-2"},
            {"vector", {3.0, 4.0}},
            {"metadata", {{"group", "two"}}}},
       }},
  };

  const auto inserted = http.Post(
      "/v1/collections/points/records/batch", request.dump(),
      "application/json");

  ASSERT_TRUE(inserted);
  ASSERT_EQ(inserted->status, 201);
  const Json body = parse_body(inserted);
  ASSERT_EQ(body["records"].size(), 2U);
  EXPECT_EQ(body["records"][0]["id"], "point-1");
  EXPECT_EQ(body["records"][0]["internal_id"], 0);
  EXPECT_EQ(body["records"][1]["id"], "point-2");
  EXPECT_EQ(body["records"][1]["internal_id"], 1);

  const auto retrieved =
      http.Get("/v1/collections/points/records/point-2");
  ASSERT_TRUE(retrieved);
  EXPECT_EQ(parse_body(retrieved)["record"]["metadata"]["group"], "two");
}

TEST_F(HttpApiTest, RejectsDuplicateIdsWithinARecordBatch) {
  auto http = client();
  ASSERT_TRUE(create_collection(http, "points", 2, "euclidean"));
  const Json request{
      {"records",
       {
           {{"id", "same"}, {"vector", {1.0, 2.0}}},
           {{"id", "same"}, {"vector", {3.0, 4.0}}},
       }},
  };

  const auto inserted = http.Post(
      "/v1/collections/points/records/batch", request.dump(),
      "application/json");

  ASSERT_TRUE(inserted);
  EXPECT_EQ(inserted->status, 422);
  EXPECT_EQ(parse_body(inserted)["error"]["code"], "INVALID_ARGUMENT");
  const auto collection = http.Get("/v1/collections/points");
  ASSERT_TRUE(collection);
  EXPECT_EQ(parse_body(collection)["collection"]["active_records"], 0);
}

TEST_F(HttpApiTest, FiltersSearchAndOptionallyReturnsMetadata) {
  auto http = client();
  ASSERT_TRUE(create_collection(http, "papers", 2, "euclidean"));
  const Json biology_recent{
      {"id", "biology-recent"},
      {"vector", {1.0, 0.0}},
      {"metadata",
       {
           {"field", "biology"},
           {"year", 2025},
           {"peer_reviewed", true},
           {"tags", {"biology", "vision"}},
       }},
  };
  const Json physics_closest{
      {"id", "physics-closest"},
      {"vector", {0.0, 0.0}},
      {"metadata",
       {
           {"field", "physics"},
           {"year", 2026},
           {"peer_reviewed", true},
       }},
  };
  const Json biology_old{
      {"id", "biology-old"},
      {"vector", {2.0, 0.0}},
      {"metadata",
       {
           {"field", "biology"},
           {"year", 2023},
           {"peer_reviewed", false},
       }},
  };
  for (const auto* record :
       {&biology_recent, &physics_closest, &biology_old}) {
    const auto inserted = http.Post("/v1/collections/papers/records",
                                    record->dump(), "application/json");
    ASSERT_TRUE(inserted);
    ASSERT_EQ(inserted->status, 201);
  }
  const Json request{
      {"vector", {0.0, 0.0}},
      {"top_k", 10},
      {"include_metadata", true},
      {"filter",
       {{"and",
         {
             {
                 {"field", "field"},
                 {"operator", "eq"},
                 {"value", "biology"},
             },
             {{"or",
               {
                   {
                       {"field", "year"},
                       {"operator", "gte"},
                       {"value", 2024},
                   },
                   {
                       {"field", "tags"},
                       {"operator", "contains"},
                       {"value", "featured"},
                   },
               }}},
         }}}},
  };

  const auto searched = http.Post("/v1/collections/papers/search",
                                  request.dump(), "application/json");

  ASSERT_TRUE(searched);
  EXPECT_EQ(searched->status, 200);
  const Json body = parse_body(searched);
  ASSERT_EQ(body["results"].size(), 1U);
  EXPECT_EQ(body["results"][0]["id"], "biology-recent");
  EXPECT_EQ(body["results"][0]["metadata"]["field"], "biology");
  EXPECT_EQ(body["results"][0]["metadata"]["year"], 2025);

  const auto retrieved =
      http.Get("/v1/collections/papers/records/biology-recent");
  ASSERT_TRUE(retrieved);
  EXPECT_EQ(parse_body(retrieved)["record"]["metadata"]["tags"],
            Json({"biology", "vision"}));
}

TEST_F(HttpApiTest, SearchesExactIndexAndOptionallyReturnsVectors) {
  auto http = client();
  ASSERT_TRUE(create_collection(http, "directions", 2, "cosine"));
  const Json aligned{{"id", "aligned"}, {"vector", {2.0, 0.0}}};
  const Json orthogonal{{"id", "orthogonal"}, {"vector", {0.0, 1.0}}};
  ASSERT_TRUE(http.Post("/v1/collections/directions/records", aligned.dump(),
                        "application/json"));
  ASSERT_TRUE(http.Post("/v1/collections/directions/records", orthogonal.dump(),
                        "application/json"));
  const Json request{
      {"vector", {1.0, 0.0}},
      {"top_k", 2},
      {"include_vector", true},
  };

  const auto searched =
      http.Post("/v1/collections/directions/search", request.dump(), "application/json");

  ASSERT_TRUE(searched);
  EXPECT_EQ(searched->status, 200);
  const Json body = parse_body(searched);
  ASSERT_EQ(body["results"].size(), 2U);
  EXPECT_EQ(body["results"][0]["id"], "aligned");
  EXPECT_DOUBLE_EQ(body["results"][0]["distance"], 0.0);
  EXPECT_EQ(body["results"][0]["vector"], Json({2.0, 0.0}));
  EXPECT_EQ(body["results"][1]["id"], "orthogonal");
  EXPECT_TRUE(body["search_time_ms"].is_number());
}

TEST_F(HttpApiTest, CreatesAndSearchesHnswCollections) {
  auto http = client();
  const Json create_request{
      {"name", "points"},
      {"dimensions", 2},
      {"distance_metric", "euclidean"},
      {"index",
       {
           {"type", "hnsw"},
           {"m", 4},
           {"ef_construction", 32},
           {"ef_search", 8},
           {"seed", 2026},
       }},
  };
  const auto created = http.Post("/v1/collections", create_request.dump(),
                                 "application/json");
  ASSERT_TRUE(created);
  ASSERT_EQ(created->status, 201);
  const Json index = parse_body(created)["collection"]["index"];
  EXPECT_EQ(index["type"], "hnsw");
  EXPECT_EQ(index["m"], 4);
  EXPECT_EQ(index["ef_construction"], 32);
  EXPECT_EQ(index["ef_search"], 8);
  EXPECT_EQ(index["seed"], 2026);

  for (std::size_t point = 0; point < 24; ++point) {
    const Json record{
        {"id", "point-" + std::to_string(point)},
        {"vector", {static_cast<double>(point), 0.0}},
    };
    const auto inserted = http.Post("/v1/collections/points/records",
                                    record.dump(), "application/json");
    ASSERT_TRUE(inserted);
    ASSERT_EQ(inserted->status, 201);
  }
  const Json search_request{
      {"vector", {10.0, 0.0}},
      {"top_k", 3},
      {"ef_search", 16},
  };
  const auto searched = http.Post("/v1/collections/points/search",
                                  search_request.dump(), "application/json");
  ASSERT_TRUE(searched);
  ASSERT_EQ(searched->status, 200);
  const Json results = parse_body(searched)["results"];
  ASSERT_EQ(results.size(), 3U);
  EXPECT_EQ(results[0]["id"], "point-10");
  EXPECT_DOUBLE_EQ(results[0]["distance"].get<double>(), 0.0);

  EXPECT_FALSE(parse_body(searched).contains("trace"));

  Json traced_request = search_request;
  traced_request["include_trace"] = true;
  const auto traced = http.Post("/v1/collections/points/search",
                                traced_request.dump(), "application/json");
  ASSERT_TRUE(traced);
  ASSERT_EQ(traced->status, 200);
  const Json traced_body = parse_body(traced);
  EXPECT_EQ(traced_body["results"], results);
  EXPECT_EQ(traced_body["trace"]["compared"], traced_body["trace"]["steps"].size());
  EXPECT_EQ(traced_body["trace"]["truncated"], false);
  EXPECT_FALSE(traced_body["trace"]["steps"].empty());

  const Json invalid_breadth{
      {"vector", {10.0, 0.0}},
      {"top_k", 1},
      {"ef_search", 0},
  };
  const auto invalid = http.Post("/v1/collections/points/search",
                                 invalid_breadth.dump(), "application/json");
  ASSERT_TRUE(invalid);
  EXPECT_EQ(invalid->status, 422);
  EXPECT_EQ(parse_body(invalid)["error"]["code"], "INVALID_ARGUMENT");
}

TEST_F(HttpApiTest, ServesConcurrentSearchAndInsertRequests) {
  constexpr std::size_t kInitialRecords = 40;
  constexpr std::size_t kInsertedRecords = 30;
  constexpr std::size_t kReaderCount = 4;
  constexpr std::size_t kSearchesPerReader = 30;
  auto setup = client();
  ASSERT_TRUE(create_collection(setup, "points", 2, "euclidean"));
  for (std::size_t point = 0; point < kInitialRecords; ++point) {
    const Json record{
        {"id", "point-" + std::to_string(point)},
        {"vector", {static_cast<double>(point),
                    static_cast<double>(point % 7U)}},
        {"metadata", {{"ordinal", point}}},
    };
    const auto inserted = setup.Post(
        "/v1/collections/points/records", record.dump(), "application/json");
    ASSERT_TRUE(inserted);
    ASSERT_EQ(inserted->status, 201);
  }

  std::atomic<bool> start{false};
  std::atomic<std::size_t> failures{0};
  std::vector<std::jthread> threads;
  threads.reserve(kReaderCount + 1U);
  for (std::size_t reader = 0; reader < kReaderCount; ++reader) {
    threads.emplace_back([this, &start, &failures, reader] {
      auto http = client();
      while (!start.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      try {
        for (std::size_t search_index = 0;
             search_index < kSearchesPerReader; ++search_index) {
          const Json request{
              {"vector",
               {static_cast<double>((reader + search_index) % 64U), 0.0}},
              {"top_k", 5},
              {"include_vector", true},
              {"include_metadata", true},
          };
          const auto searched = http.Post(
              "/v1/collections/points/search", request.dump(),
              "application/json");
          if (!searched || searched->status != 200) {
            failures.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          const Json results = parse_body(searched)["results"];
          if (results.empty()) {
            failures.fetch_add(1, std::memory_order_relaxed);
          }
          for (const auto& result : results) {
            if (!result.contains("vector") ||
                !result.contains("metadata")) {
              failures.fetch_add(1, std::memory_order_relaxed);
            }
          }
        }
      } catch (...) {
        failures.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  threads.emplace_back([this, &start, &failures] {
    auto http = client();
    while (!start.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    try {
      for (std::size_t point = kInitialRecords;
           point < kInitialRecords + kInsertedRecords; ++point) {
        const Json record{
            {"id", "point-" + std::to_string(point)},
            {"vector", {static_cast<double>(point),
                        static_cast<double>(point % 7U)}},
            {"metadata", {{"ordinal", point}}},
        };
        const auto inserted =
            http.Post("/v1/collections/points/records", record.dump(),
                      "application/json");
        if (!inserted || inserted->status != 201) {
          failures.fetch_add(1, std::memory_order_relaxed);
        }
      }
    } catch (...) {
      failures.fetch_add(1, std::memory_order_relaxed);
    }
  });

  start.store(true, std::memory_order_release);
  threads.clear();

  EXPECT_EQ(failures.load(std::memory_order_relaxed), 0U);
  const auto inspected = setup.Get("/v1/collections/points");
  ASSERT_TRUE(inspected);
  ASSERT_EQ(inspected->status, 200);
  EXPECT_EQ(parse_body(inspected)["collection"]["active_records"],
            kInitialRecords + kInsertedRecords);
}

TEST_F(HttpApiTest, ReturnsStructuredRequestValidationErrors) {
  auto http = client();

  const auto malformed = http.Post("/v1/collections", "{", "application/json");
  ASSERT_TRUE(malformed);
  EXPECT_EQ(malformed->status, 400);
  EXPECT_EQ(parse_body(malformed)["error"]["code"], "INVALID_JSON");

  const Json hnsw{
      {"name", "papers"},
      {"dimensions", 3},
      {"distance_metric", "cosine"},
      {"index", {{"type", "hnsw"}, {"m", 1}}},
  };
  const auto invalid_hnsw =
      http.Post("/v1/collections", hnsw.dump(), "application/json");
  ASSERT_TRUE(invalid_hnsw);
  EXPECT_EQ(invalid_hnsw->status, 422);
  EXPECT_EQ(parse_body(invalid_hnsw)["error"]["code"], "INVALID_ARGUMENT");

  ASSERT_TRUE(create_collection(http));
  const Json wrong_dimensions{{"id", "record"}, {"vector", {1.0, 2.0}}};
  const auto invalid_vector = http.Post("/v1/collections/papers/records",
                                        wrong_dimensions.dump(), "application/json");
  ASSERT_TRUE(invalid_vector);
  EXPECT_EQ(invalid_vector->status, 422);
  EXPECT_EQ(parse_body(invalid_vector)["error"]["code"], "DIMENSION_MISMATCH");

  const Json invalid_search{{"vector", {1.0, 2.0, 3.0}}, {"top_k", 0}};
  const auto top_k =
      http.Post("/v1/collections/papers/search", invalid_search.dump(), "application/json");
  ASSERT_TRUE(top_k);
  EXPECT_EQ(top_k->status, 422);
  EXPECT_EQ(parse_body(top_k)["error"]["code"], "INVALID_TOP_K");

  const Json exact_with_ef{
      {"vector", {1.0, 2.0, 3.0}},
      {"top_k", 1},
      {"ef_search", 8},
  };
  const auto invalid_exact_option =
      http.Post("/v1/collections/papers/search", exact_with_ef.dump(),
                "application/json");
  ASSERT_TRUE(invalid_exact_option);
  EXPECT_EQ(invalid_exact_option->status, 422);
  EXPECT_EQ(parse_body(invalid_exact_option)["error"]["code"],
            "INVALID_ARGUMENT");

  const Json invalid_metadata{
      {"id", "nested"},
      {"vector", {1.0, 2.0, 3.0}},
      {"metadata", {{"nested", {{"unsupported", true}}}}},
  };
  const auto metadata =
      http.Post("/v1/collections/papers/records", invalid_metadata.dump(),
                "application/json");
  ASSERT_TRUE(metadata);
  EXPECT_EQ(metadata->status, 422);
  EXPECT_EQ(parse_body(metadata)["error"]["code"], "INVALID_METADATA");

  const Json oversized_integer_metadata{
      {"id", "oversized-integer"},
      {"vector", {1.0, 2.0, 3.0}},
      {"metadata",
       {{"value", std::numeric_limits<std::uint64_t>::max()}}},
  };
  const auto oversized_integer =
      http.Post("/v1/collections/papers/records",
                oversized_integer_metadata.dump(), "application/json");
  ASSERT_TRUE(oversized_integer);
  EXPECT_EQ(oversized_integer->status, 422);
  EXPECT_EQ(parse_body(oversized_integer)["error"]["code"],
            "INVALID_METADATA");

  const Json invalid_filter{
      {"vector", {1.0, 2.0, 3.0}},
      {"top_k", 1},
      {"filter",
       {
           {"field", "year"},
           {"operator", "gte"},
           {"value", "2024"},
       }},
  };
  const auto filter =
      http.Post("/v1/collections/papers/search", invalid_filter.dump(),
                "application/json");
  ASSERT_TRUE(filter);
  EXPECT_EQ(filter->status, 422);
  EXPECT_EQ(parse_body(filter)["error"]["code"], "INVALID_FILTER");

  const auto missing_route = http.Get("/v1/does-not-exist");
  ASSERT_TRUE(missing_route);
  EXPECT_EQ(missing_route->status, 404);
  EXPECT_EQ(parse_body(missing_route)["error"]["code"], "ROUTE_NOT_FOUND");
}

TEST_F(HttpApiTest, RejectsBodiesAboveConfiguredLimit) {
  auto http = client();
  const std::string oversized(wick::api::kMaxRequestBytes + 1, ' ');

  const auto response = http.Post("/v1/collections", oversized, "application/json");

  ASSERT_TRUE(response);
  EXPECT_EQ(response->status, 413);
  EXPECT_EQ(parse_body(response)["error"]["code"], "PAYLOAD_TOO_LARGE");
}

}  // namespace
