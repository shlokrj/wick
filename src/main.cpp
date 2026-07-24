#include <array>
#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "rune/api/http_server.hpp"
#include "rune/collection.hpp"
#include "rune/error.hpp"
#include "rune/service/rune_service.hpp"
#include "rune/version.hpp"
#include "rune/vector/distance.hpp"

namespace {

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
            << "  " << executable << " serve [--host <address>] [--port <number>]\n";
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

    std::cerr << "unknown or incomplete argument: " << argument << '\n';
    return EXIT_FAILURE;
  }

  rune::RuneService service;
  rune::api::HttpServer server(service);
  std::cout << "rune " << rune::kVersion << " listening on http://" << host << ':' << port << '\n';
  if (!server.listen(host, port)) {
    std::cerr << "failed to listen on " << host << ':' << port << '\n';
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
