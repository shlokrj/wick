#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "wick/api/http_server.hpp"
#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/service/wick_service.hpp"
#include "wick/version.hpp"
#include "wick/vector/distance.hpp"

namespace {

volatile std::sig_atomic_t shutdown_signal = 0;

void request_shutdown(int signal) {
  shutdown_signal = signal;
}

int report_error(const wick::Error& error) {
  std::cerr << wick::to_string(error.code) << ": " << error.message << '\n';
  return EXIT_FAILURE;
}

struct DemoRecord {
  std::string_view id;
  std::array<float, 3> vector;
};

int run_demo() {
  auto created = wick::Collection::create(
      {.name = "demo", .dimensions = 3, .metric = wick::vector::DistanceMetric::kCosine});
  if (!created) {
    return report_error(created.error());
  }
  auto collection = std::move(created).value();

  constexpr std::array<DemoRecord, 3> kRecords{{
      {.id = "systems", .vector = {0.98F, 0.18F, 0.02F}},
      {.id = "databases", .vector = {0.91F, 0.34F, 0.04F}},
      {.id = "graphics", .vector = {0.05F, 0.12F, 0.99F}},
  }};

  for (const auto& record : kRecords) {
    const auto inserted = collection.insert(std::string(record.id), record.vector);
    if (!inserted) {
      return report_error(inserted.error());
    }
  }

  constexpr std::array<float, 3> kQuery{1.0F, 0.25F, 0.0F};
  const auto searched = collection.search(kQuery, 2);
  if (!searched) {
    return report_error(searched.error());
  }

  std::cout << "wick " << wick::kVersion << " exact cosine search\n";
  for (const auto& result : searched.value()) {
    std::cout << result.external_id << " distance=" << std::fixed << std::setprecision(6)
              << result.distance << '\n';
  }

  return EXIT_SUCCESS;
}

void print_usage(std::string_view executable) {
  std::cout << "usage:\n"
            << "  " << executable << " demo\n"
            << "  " << executable
            << " serve [--host <address>] [--port <number>] [--data-dir <path>]\n"
            << "  " << executable
            << " stats [--data-dir <path>] [--collection <name>]\n"
            << "  " << executable
            << " compact [--data-dir <path>] [--collection <name>]\n";
}

bool parse_port(std::string_view value, int& port) {
  int parsed = 0;
  const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
  if (error != std::errc{} || end != value.data() + value.size() || parsed < 1 ||
      parsed > 65'535) {
    return false;
  }
  port = parsed;
  return true;
}

int run_server(int argument_count, char** arguments) {
  std::string host = "127.0.0.1";
  int port = 8080;
  std::filesystem::path data_directory = "wick-data";

  for (int index = 2; index < argument_count; ++index) {
    const std::string_view argument = arguments[index];
    if (argument == "--host" && index + 1 < argument_count) {
      host = arguments[++index];
      continue;
    }
    if (argument == "--port" && index + 1 < argument_count) {
      if (!parse_port(arguments[++index], port)) {
        std::cerr << "invalid port: " << arguments[index] << '\n';
        return EXIT_FAILURE;
      }
      continue;
    }
    if (argument == "--data-dir" && index + 1 < argument_count) {
      data_directory = arguments[++index];
      if (data_directory.empty()) {
        std::cerr << "data directory must not be empty\n";
        return EXIT_FAILURE;
      }
      continue;
    }

    std::cerr << "unknown or incomplete argument: " << argument << '\n';
    return EXIT_FAILURE;
  }

  auto opened = wick::WickService::open(data_directory);
  if (!opened) {
    return report_error(opened.error());
  }
  wick::api::HttpServer server(*opened.value());
  if (!server.bind_to_port(host, port)) {
    std::cerr << "failed to bind " << host << ':' << port << '\n';
    return EXIT_FAILURE;
  }
  if (std::signal(SIGINT, request_shutdown) == SIG_ERR ||
      std::signal(SIGTERM, request_shutdown) == SIG_ERR) {
    std::cerr << "failed to install shutdown signal handlers\n";
    return EXIT_FAILURE;
  }

  std::atomic_bool listener_finished{false};
  std::atomic_bool listener_succeeded{false};
  std::jthread listener([&] {
    listener_succeeded.store(server.listen_after_bind(), std::memory_order_release);
    listener_finished.store(true, std::memory_order_release);
  });
  std::cout << "wick " << wick::kVersion << " listening on http://" << host << ':' << port << '\n';
  std::cout << "persistent data: " << data_directory << '\n';

  while (shutdown_signal == 0 &&
         !listener_finished.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  if (shutdown_signal != 0) {
    server.stop();
  }
  if (listener.joinable()) {
    listener.join();
  }

  const auto close_status = opened.value()->close();
  if (!close_status) {
    return report_error(close_status.error());
  }
  if (shutdown_signal == 0 &&
      !listener_succeeded.load(std::memory_order_acquire)) {
    std::cerr << "HTTP listener stopped unexpectedly\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

struct MaintenanceOptions {
  std::filesystem::path data_directory{"wick-data"};
  std::optional<std::string> collection;
};

bool parse_maintenance_options(int argument_count, char** arguments,
                               MaintenanceOptions& options) {
  for (int index = 2; index < argument_count; ++index) {
    const std::string_view argument = arguments[index];
    if (argument == "--data-dir" && index + 1 < argument_count) {
      options.data_directory = arguments[++index];
      if (options.data_directory.empty()) {
        std::cerr << "data directory must not be empty\n";
        return false;
      }
      continue;
    }
    if (argument == "--collection" && index + 1 < argument_count) {
      options.collection = arguments[++index];
      if (options.collection->empty()) {
        std::cerr << "collection name must not be empty\n";
        return false;
      }
      continue;
    }
    std::cerr << "unknown or incomplete argument: " << argument << '\n';
    return false;
  }
  return true;
}

wick::Result<std::vector<std::string>> maintenance_targets(
    wick::WickService& service,
    const std::optional<std::string>& requested) {
  if (requested.has_value()) {
    auto collection = service.get_collection(*requested);
    if (!collection) {
      return wick::Result<std::vector<std::string>>::failure(
          collection.error());
    }
    return wick::Result<std::vector<std::string>>::success(
        {*requested});
  }
  std::vector<std::string> names;
  for (const auto& collection : service.list_collections()) {
    names.push_back(collection.config.name);
  }
  return wick::Result<std::vector<std::string>>::success(
      std::move(names));
}

int run_stats(int argument_count, char** arguments) {
  MaintenanceOptions options;
  if (!parse_maintenance_options(argument_count, arguments, options)) {
    return EXIT_FAILURE;
  }
  auto opened = wick::WickService::open(options.data_directory);
  if (!opened) {
    return report_error(opened.error());
  }
  auto targets =
      maintenance_targets(*opened.value(), options.collection);
  if (!targets) {
    return report_error(targets.error());
  }
  for (const auto& name : targets.value()) {
    auto stats = opened.value()->maintenance_stats(name);
    if (!stats) {
      return report_error(stats.error());
    }
    std::cout << "collection=" << stats.value().name
              << " active=" << stats.value().active_records
              << " allocated=" << stats.value().allocated_records
              << " tombstones=" << stats.value().tombstone_records
              << " tombstone_ratio=" << std::fixed
              << std::setprecision(3) << stats.value().tombstone_ratio
              << " primary_bytes="
              << stats.value().primary_physical_bytes
              << " compacted_bytes="
              << stats.value().compacted_physical_bytes
              << " reclaimable_bytes="
              << stats.value().reclaimable_physical_bytes << '\n';
  }
  const auto close_status = opened.value()->close();
  return close_status ? EXIT_SUCCESS : report_error(close_status.error());
}

int run_compaction(int argument_count, char** arguments) {
  MaintenanceOptions options;
  if (!parse_maintenance_options(argument_count, arguments, options)) {
    return EXIT_FAILURE;
  }
  auto opened = wick::WickService::open(options.data_directory);
  if (!opened) {
    return report_error(opened.error());
  }
  auto targets =
      maintenance_targets(*opened.value(), options.collection);
  if (!targets) {
    return report_error(targets.error());
  }
  for (const auto& name : targets.value()) {
    auto compacted = opened.value()->compact_collection(name);
    if (!compacted) {
      return report_error(compacted.error());
    }
    std::cout << "collection=" << name
              << " records_reclaimed="
              << compacted.value().records_reclaimed
              << " bytes_before="
              << compacted.value().primary_bytes_before
              << " bytes_after="
              << compacted.value().primary_bytes_after
              << " bytes_reclaimed="
              << compacted.value().primary_bytes_reclaimed
              << " index_rebuilt="
              << (compacted.value().index_rebuilt ? "true" : "false")
              << '\n';
  }
  const auto close_status = opened.value()->close();
  return close_status ? EXIT_SUCCESS : report_error(close_status.error());
}

}  // namespace

int main(int argument_count, char** arguments) {
  if (argument_count == 1) {
    return run_demo();
  }

  const std::string_view command = arguments[1];
  if (command == "demo") {
    return run_demo();
  }
  if (command == "serve") {
    return run_server(argument_count, arguments);
  }
  if (command == "stats") {
    return run_stats(argument_count, arguments);
  }
  if (command == "compact") {
    return run_compaction(argument_count, arguments);
  }

  print_usage(arguments[0]);
  return EXIT_FAILURE;
}
