#include <array>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

#include "rune/collection.hpp"
#include "rune/error.hpp"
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

}  // namespace

int main() {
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
