#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <unistd.h>

#include "wick/error.hpp"
#include "wick/storage/buffer_pool.hpp"
#include "wick/storage/page.hpp"
#include "wick/storage/page_manager.hpp"

namespace {

struct BenchmarkConfig {
  std::size_t pages{64};
  std::size_t reads{100'000};
};

bool parse_size(std::string_view text, std::size_t& value) {
  std::size_t parsed = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), parsed);
  if (error != std::errc{} || end != text.data() + text.size() ||
      parsed == 0) {
    return false;
  }
  value = parsed;
  return true;
}

bool parse_arguments(int count, char** values,
                     BenchmarkConfig& config) {
  for (int index = 1; index < count; index += 2) {
    if (index + 1 >= count) {
      return false;
    }
    const std::string_view option = values[index];
    std::size_t* destination = nullptr;
    if (option == "--pages") {
      destination = &config.pages;
    } else if (option == "--reads") {
      destination = &config.reads;
    } else {
      return false;
    }
    if (!parse_size(values[index + 1], *destination)) {
      return false;
    }
  }
  return config.pages >= 2;
}

using Clock = std::chrono::steady_clock;

template <typename Operation>
double elapsed_ms(Operation&& operation) {
  const auto started = Clock::now();
  std::forward<Operation>(operation)();
  return std::chrono::duration<double, std::milli>(
             Clock::now() - started)
      .count();
}

int report_error(const wick::Error& error) {
  std::cerr << wick::to_string(error.code) << ": " << error.message
            << '\n';
  return EXIT_FAILURE;
}

struct TemporaryFile {
  std::filesystem::path path;

  ~TemporaryFile() {
    std::error_code error;
    std::filesystem::remove(path, error);
  }
};

struct WorkloadResult {
  double milliseconds;
  wick::storage::BufferPoolMetrics metrics;
  std::uint64_t checksum;
};

wick::Result<WorkloadResult> run_workload(
    const std::filesystem::path& path, std::size_t capacity,
    std::size_t pages, std::size_t reads, bool prewarm) {
  auto pool = wick::storage::BufferPool::open(
      path, capacity, wick::storage::PageFileMode::kOpenExisting);
  if (!pool) {
    return wick::Result<WorkloadResult>::failure(pool.error());
  }
  if (prewarm) {
    for (std::size_t index = 0; index < pages; ++index) {
      auto page = pool.value()->fetch_page(index);
      if (!page) {
        return wick::Result<WorkloadResult>::failure(page.error());
      }
    }
  }
  pool.value()->reset_metrics();

  wick::Error failure{};
  bool failed = false;
  std::uint64_t checksum = 0;
  const double milliseconds = elapsed_ms([&] {
    for (std::size_t index = 0; index < reads; ++index) {
      auto page = pool.value()->fetch_page(index % pages);
      if (!page) {
        failure = page.error();
        failed = true;
        return;
      }
      checksum += std::to_integer<std::uint8_t>(
          page.value().payload().front());
    }
  });
  if (failed) {
    return wick::Result<WorkloadResult>::failure(failure);
  }
  return wick::Result<WorkloadResult>::success({
      .milliseconds = milliseconds,
      .metrics = pool.value()->metrics(),
      .checksum = checksum,
  });
}

}  // namespace

int main(int argument_count, char** arguments) {
  BenchmarkConfig config;
  if (!parse_arguments(argument_count, arguments, config)) {
    std::cerr
        << "usage: wick_buffer_pool_benchmark [--pages N] [--reads N]\n";
    return EXIT_FAILURE;
  }

  TemporaryFile file{
      .path = std::filesystem::temp_directory_path() /
              ("wick-buffer-benchmark-" +
               std::to_string(::getpid()) + ".dat"),
  };
  std::error_code error;
  std::filesystem::remove(file.path, error);
  auto manager = wick::storage::PageManager::open(
      file.path, wick::storage::PageFileMode::kCreateNew);
  if (!manager) {
    return report_error(manager.error());
  }
  for (std::size_t index = 0; index < config.pages; ++index) {
    auto page = manager.value()->allocate_page();
    if (!page) {
      return report_error(page.error());
    }
    page.value().mutable_payload()[0] =
        static_cast<std::byte>((index % 251U) + 1U);
    const auto resize = page.value().resize(1);
    if (!resize) {
      return report_error(resize.error());
    }
    const auto written = manager.value()->write_page(page.value());
    if (!written) {
      return report_error(written.error());
    }
  }
  const auto flushed = manager.value()->flush();
  if (!flushed) {
    return report_error(flushed.error());
  }
  manager.value().reset();

  auto cold = run_workload(file.path, 1, config.pages, config.reads,
                           false);
  if (!cold) {
    return report_error(cold.error());
  }
  auto warm = run_workload(file.path, config.pages, config.pages,
                           config.reads, true);
  if (!warm) {
    return report_error(warm.error());
  }
  if (cold.value().checksum != warm.value().checksum) {
    std::cerr << "benchmark workloads produced different checksums\n";
    return EXIT_FAILURE;
  }

  const double reads = static_cast<double>(config.reads);
  std::cout << std::fixed << std::setprecision(3)
            << "wick buffer pool benchmark\n"
            << "pages=" << config.pages << " reads=" << config.reads
            << " page_bytes=" << wick::storage::kPageSize << '\n'
            << "cold_capacity=1"
            << " elapsed_ms=" << cold.value().milliseconds
            << " ns_per_read="
            << cold.value().milliseconds * 1'000'000.0 / reads
            << " hits=" << cold.value().metrics.hits
            << " misses=" << cold.value().metrics.misses
            << " hit_rate=" << cold.value().metrics.hit_rate()
            << " evictions=" << cold.value().metrics.evictions << '\n'
            << "warm_capacity=" << config.pages
            << " elapsed_ms=" << warm.value().milliseconds
            << " ns_per_read="
            << warm.value().milliseconds * 1'000'000.0 / reads
            << " hits=" << warm.value().metrics.hits
            << " misses=" << warm.value().metrics.misses
            << " hit_rate=" << warm.value().metrics.hit_rate()
            << " evictions=" << warm.value().metrics.evictions << '\n'
            << "warm_speedup="
            << cold.value().milliseconds / warm.value().milliseconds
            << "x checksum=" << warm.value().checksum << '\n';
  return EXIT_SUCCESS;
}
