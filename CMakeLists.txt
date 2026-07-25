cmake_minimum_required(VERSION 3.24)

project(
  rune
  VERSION 0.1.0
  DESCRIPTION "A lightweight vector database implemented in C++"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(RUNE_WARNINGS_AS_ERRORS "Treat Rune compiler warnings as errors" OFF)
option(RUNE_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(RUNE_ENABLE_THREAD_SANITIZER "Enable ThreadSanitizer" OFF)
option(RUNE_BUILD_BENCHMARKS "Build Rune's reproducible benchmark programs" OFF)

if(RUNE_ENABLE_SANITIZERS AND RUNE_ENABLE_THREAD_SANITIZER)
  message(FATAL_ERROR "ASan/UBSan and ThreadSanitizer cannot be enabled together")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Dependencies)
include(Sanitizers)

rune_fetch_runtime_dependencies()

add_library(
  rune_core
  STATIC
    src/common/checksum.cpp
    src/storage/buffer_pool.cpp
    src/collection.cpp
    src/index/hnsw_index.cpp
    src/index/hnsw_snapshot.cpp
    src/index/vector_index.cpp
    src/metadata.cpp
    src/service/rune_service.cpp
    src/storage/page.cpp
    src/storage/page_manager.cpp
    src/storage/paged_file.cpp
    src/storage/serializer.cpp
    src/storage/storage_engine.cpp
    src/vector/distance.cpp
    src/vector/validation.cpp
    src/wal/log_record.cpp
)
add_library(rune::core ALIAS rune_core)

target_include_directories(
  rune_core
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)
target_link_libraries(rune_core PRIVATE nlohmann_json::nlohmann_json)

rune_set_project_warnings(rune_core)
rune_enable_sanitizers(rune_core)

add_library(
  rune_http
  STATIC
    src/api/http_server.cpp
    src/api/metadata_json.cpp
)
add_library(rune::http ALIAS rune_http)
target_include_directories(
  rune_http
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)
target_link_libraries(
  rune_http
  PUBLIC rune::core
  PRIVATE httplib::httplib nlohmann_json::nlohmann_json
)
rune_set_project_warnings(rune_http)
rune_enable_sanitizers(rune_http)

add_executable(rune src/main.cpp)
target_link_libraries(rune PRIVATE rune::http)
rune_set_project_warnings(rune)

if(RUNE_BUILD_BENCHMARKS)
  add_executable(rune_hnsw_benchmark benchmarks/hnsw_benchmark.cpp)
  target_link_libraries(rune_hnsw_benchmark PRIVATE rune::core)
  rune_set_project_warnings(rune_hnsw_benchmark)
  rune_enable_sanitizers(rune_hnsw_benchmark)

  add_executable(
    rune_buffer_pool_benchmark
    benchmarks/buffer_pool_benchmark.cpp
  )
  target_link_libraries(rune_buffer_pool_benchmark PRIVATE rune::core)
  rune_set_project_warnings(rune_buffer_pool_benchmark)
  rune_enable_sanitizers(rune_buffer_pool_benchmark)
endif()

include(CTest)

if(BUILD_TESTING)
  rune_fetch_test_dependencies()

  add_executable(
    rune_tests
    tests/collection_test.cpp
    tests/checksum_test.cpp
    tests/distance_test.cpp
    tests/hnsw_index_test.cpp
    tests/metadata_test.cpp
    tests/service_test.cpp
    tests/storage/buffer_pool_test.cpp
    tests/storage/page_test.cpp
    tests/storage/page_manager_test.cpp
    tests/storage/paged_file_test.cpp
    tests/storage/serializer_test.cpp
    tests/storage/storage_engine_test.cpp
    tests/validation_test.cpp
    tests/version_test.cpp
    tests/wal/log_record_test.cpp
  )
  target_link_libraries(rune_tests PRIVATE rune::core GTest::gtest_main)
  rune_set_project_warnings(rune_tests)

  add_executable(rune_api_tests tests/api/http_api_test.cpp)
  target_link_libraries(
    rune_api_tests
    PRIVATE
      rune::http
      GTest::gtest_main
      httplib::httplib
      nlohmann_json::nlohmann_json
  )
  rune_set_project_warnings(rune_api_tests)

  include(GoogleTest)
  gtest_discover_tests(rune_tests)
  gtest_discover_tests(rune_api_tests TEST_PREFIX "api.")
endif()
