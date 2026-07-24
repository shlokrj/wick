#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include "rune/api/http_server.hpp"
#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/service/rune_service.hpp"
#include "rune/version.hpp"
#include "rune/vector/distance.hpp"

namespace {

volatile std::sig_atomic_t shutdown_signal = 0;

void request_shutdown(int signal) {
  shutdown_signal = signal;
}

int report_error(const rune::Error& error) {
  std::cerr << rune::to_string(error.code) << ": " << error.message << '\n';
  return EXIT_FAILURE;
}

struct DemoRecord {
  std::string_view id;
  std::array<float, 3> vector;
};

int run_demo() {
  auto created = rune::Collection::create(
      {.name = "demo", .dimensions = 3, .metric = rune::vector::DistanceMetric::kCosine});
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

  std::cout << "rune " << rune::kVersion << " exact cosine search\n";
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
            << " serve [--host <address>] [--port <number>] [--data-dir <path>]\n";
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
  std::filesystem::path data_directory = "rune-data";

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

  auto opened = rune::RuneService::open(data_directory);
  if (!opened) {
    return report_error(opened.error());
  }
  rune::api::HttpServer server(*opened.value());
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
  std::cout << "rune " << rune::kVersion << " listening on http://" << host << ':' << port << '\n';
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

  print_usage(arguments[0]);
  return EXIT_FAILURE;
}
