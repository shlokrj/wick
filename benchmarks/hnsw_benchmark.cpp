#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "wick/collection.hpp"
#include "wick/error.hpp"
#include "wick/index/index_config.hpp"
#include "wick/index/vector_index.hpp"
#include "wick/record.hpp"
#include "wick/vector/distance.hpp"

namespace {

struct BenchmarkConfig {
  std::size_t vectors{10'000};
  std::size_t dimensions{32};
  std::size_t queries{100};
  std::size_t top_k{10};
  std::size_t ef_search{64};
  std::uint64_t seed{2026};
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

bool parse_arguments(int count, char** values, BenchmarkConfig& config) {
  for (int index = 1; index < count; index += 2) {
    if (index + 1 >= count) {
      return false;
    }
    const std::string_view option = values[index];
    std::size_t* destination = nullptr;
    if (option == "--vectors") {
      destination = &config.vectors;
    } else if (option == "--dimensions") {
      destination = &config.dimensions;
    } else if (option == "--queries") {
      destination = &config.queries;
    } else if (option == "--top-k") {
      destination = &config.top_k;
    } else if (option == "--ef-search") {
      destination = &config.ef_search;
    } else {
      return false;
    }
    if (!parse_size(values[index + 1], *destination)) {
      return false;
    }
  }
  return true;
}

std::string_view compiler_name() {
#if defined(__clang__)
  return "clang";
#elif defined(__GNUC__)
  return "gcc";
#else
  return "unknown";
#endif
}

std::string_view build_mode() {
#if defined(NDEBUG)
  return "release";
#else
  return "debug";
#endif
}

using Clock = std::chrono::steady_clock;

template <typename Operation>
double elapsed_ms(Operation&& operation) {
  const auto started = Clock::now();
  std::forward<Operation>(operation)();
  return std::chrono::duration<double, std::milli>(Clock::now() - started)
      .count();
}

int report_error(const wick::Error& error) {
  std::cerr << wick::to_string(error.code) << ": " << error.message << '\n';
  return EXIT_FAILURE;
}

}  // namespace

int main(int argument_count, char** arguments) {
  BenchmarkConfig config;
  if (!parse_arguments(argument_count, arguments, config) ||
      config.top_k > config.vectors ||
      config.ef_search > wick::index::kMaxHnswEf) {
    std::cerr
        << "usage: wick_hnsw_benchmark [--vectors N] [--dimensions N] "
           "[--queries N] [--top-k N] [--ef-search N]\n";
    return EXIT_FAILURE;
  }

  auto exact_created = wick::Collection::create({
      .name = "exact",
      .dimensions = config.dimensions,
      .metric = wick::vector::DistanceMetric::kEuclidean,
  });
  auto hnsw_created = wick::Collection::create({
      .name = "hnsw",
      .dimensions = config.dimensions,
      .metric = wick::vector::DistanceMetric::kEuclidean,
      .index =
          {
              .type = wick::index::IndexType::kHnsw,
              .hnsw =
                  {
                      .m = 16,
                      .ef_construction = 128,
                      .ef_search = config.ef_search,
                      .seed = config.seed,
                  },
          },
  });
  if (!exact_created) {
    return report_error(exact_created.error());
  }
  if (!hnsw_created) {
    return report_error(hnsw_created.error());
  }
  wick::Collection exact = std::move(exact_created).value();
  wick::Collection hnsw = std::move(hnsw_created).value();

  std::mt19937 generator(static_cast<std::uint32_t>(config.seed));
  std::normal_distribution<float> distribution(0.0F, 1.0F);
  std::vector<std::vector<float>> vectors(
      config.vectors, std::vector<float>(config.dimensions));
  std::vector<std::vector<float>> queries(
      config.queries, std::vector<float>(config.dimensions));
  for (auto& vector : vectors) {
    std::ranges::generate(vector, [&] { return distribution(generator); });
  }
  for (auto& query : queries) {
    std::ranges::generate(query, [&] { return distribution(generator); });
  }

  wick::Error insertion_error;
  bool insertion_failed = false;
  const double exact_build_ms = elapsed_ms([&] {
    for (std::size_t index = 0; index < vectors.size(); ++index) {
      auto inserted =
          exact.insert("point-" + std::to_string(index), vectors[index]);
      if (!inserted) {
        insertion_error = inserted.error();
        insertion_failed = true;
        return;
      }
    }
  });
  if (insertion_failed) {
    return report_error(insertion_error);
  }
  const double hnsw_build_ms = elapsed_ms([&] {
    for (std::size_t index = 0; index < vectors.size(); ++index) {
      auto inserted =
          hnsw.insert("point-" + std::to_string(index), vectors[index]);
      if (!inserted) {
        insertion_error = inserted.error();
        insertion_failed = true;
        return;
      }
    }
  });
  if (insertion_failed) {
    return report_error(insertion_error);
  }

  std::vector<std::vector<wick::SearchResult>> ground_truth;
  ground_truth.reserve(queries.size());
  wick::Error search_error;
  bool search_failed = false;
  const double exact_search_ms = elapsed_ms([&] {
    for (const auto& query : queries) {
      auto searched = exact.search(query, config.top_k);
      if (!searched) {
        search_error = searched.error();
        search_failed = true;
        return;
      }
      ground_truth.push_back(std::move(searched).value());
    }
  });
  if (search_failed) {
    return report_error(search_error);
  }

  std::size_t recall_matches = 0;
  const double hnsw_search_ms = elapsed_ms([&] {
    for (std::size_t query_index = 0; query_index < queries.size();
         ++query_index) {
      auto searched = hnsw.search(
          queries[query_index], config.top_k, nullptr,
          {.ef_search = config.ef_search});
      if (!searched) {
        search_error = searched.error();
        search_failed = true;
        return;
      }
      std::unordered_set<std::string_view> exact_ids;
      for (const auto& result : ground_truth[query_index]) {
        exact_ids.insert(result.external_id);
      }
      for (const auto& result : searched.value()) {
        recall_matches += exact_ids.contains(result.external_id) ? 1U : 0U;
      }
    }
  });
  if (search_failed) {
    return report_error(search_error);
  }

  const double recall =
      static_cast<double>(recall_matches) /
      static_cast<double>(config.queries * config.top_k);
  const double query_count = static_cast<double>(config.queries);
  const double exact_per_query = exact_search_ms / query_count;
  const double hnsw_per_query = hnsw_search_ms / query_count;

  std::cout << std::fixed << std::setprecision(3)
            << "wick hnsw benchmark\n"
            << "compiler=" << compiler_name() << " build=" << build_mode()
            << " hardware_threads=" << std::thread::hardware_concurrency()
            << '\n'
            << "vectors=" << config.vectors
            << " dimensions=" << config.dimensions
            << " queries=" << config.queries << " top_k=" << config.top_k
            << '\n'
            << "m=16 ef_construction=128 ef_search=" << config.ef_search
            << " seed=" << config.seed << '\n'
            << "exact_build_ms=" << exact_build_ms
            << " hnsw_build_ms=" << hnsw_build_ms << '\n'
            << "exact_query_mean_ms=" << exact_per_query
            << " hnsw_query_mean_ms=" << hnsw_per_query
            << " speedup=" << exact_per_query / hnsw_per_query << "x\n"
            << "recall_at_" << config.top_k << '=' << recall << '\n';
  return EXIT_SUCCESS;
}
