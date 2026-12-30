cmake_minimum_required(VERSION 3.24)

project(
  wick
  VERSION 0.1.0
  DESCRIPTION "A lightweight vector database implemented in C++"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(WICK_WARNINGS_AS_ERRORS "Treat wick compiler warnings as errors" OFF)
option(WICK_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(WICK_ENABLE_THREAD_SANITIZER "Enable ThreadSanitizer" OFF)
option(WICK_BUILD_BENCHMARKS "Build wick's reproducible benchmark programs" OFF)

if(WICK_ENABLE_SANITIZERS AND WICK_ENABLE_THREAD_SANITIZER)
  message(FATAL_ERROR "ASan/UBSan and ThreadSanitizer cannot be enabled together")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Dependencies)
include(Sanitizers)

wick_fetch_runtime_dependencies()

add_library(
  wick_core
  STATIC
    src/common/checksum.cpp
    src/storage/buffer_pool.cpp
    src/collection.cpp
    src/index/hnsw_index.cpp
    src/index/hnsw_snapshot.cpp
    src/index/vector_index.cpp
    src/metadata.cpp
    src/service/wick_service.cpp
    src/storage/page.cpp
    src/storage/page_manager.cpp
    src/storage/paged_file.cpp
    src/storage/serializer.cpp
    src/storage/storage_engine.cpp
    src/vector/distance.cpp
    src/vector/validation.cpp
    src/wal/log_record.cpp
)
add_library(wick::core ALIAS wick_core)

target_include_directories(
  wick_core
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)
target_link_libraries(wick_core PRIVATE nlohmann_json::nlohmann_json)

wick_set_project_warnings(wick_core)
wick_enable_sanitizers(wick_core)

add_library(
  wick_http
  STATIC
    src/api/http_server.cpp
    src/api/metadata_json.cpp
)
add_library(wick::http ALIAS wick_http)
target_include_directories(
  wick_http
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)
target_link_libraries(
  wick_http
  PUBLIC wick::core
  PRIVATE httplib::httplib nlohmann_json::nlohmann_json
)
wick_set_project_warnings(wick_http)
wick_enable_sanitizers(wick_http)

add_executable(wick src/main.cpp)
target_link_libraries(wick PRIVATE wick::http)
wick_set_project_warnings(wick)

if(WICK_BUILD_BENCHMARKS)
  add_executable(wick_hnsw_benchmark benchmarks/hnsw_benchmark.cpp)
  target_link_libraries(wick_hnsw_benchmark PRIVATE wick::core)
  wick_set_project_warnings(wick_hnsw_benchmark)
  wick_enable_sanitizers(wick_hnsw_benchmark)

  add_executable(
    wick_buffer_pool_benchmark
    benchmarks/buffer_pool_benchmark.cpp
  )
  target_link_libraries(wick_buffer_pool_benchmark PRIVATE wick::core)
  wick_set_project_warnings(wick_buffer_pool_benchmark)
  wick_enable_sanitizers(wick_buffer_pool_benchmark)
endif()

include(CTest)

if(BUILD_TESTING)
  wick_fetch_test_dependencies()

  add_executable(
    wick_tests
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
  target_link_libraries(wick_tests PRIVATE wick::core GTest::gtest_main)
  wick_set_project_warnings(wick_tests)

  add_executable(wick_api_tests tests/api/http_api_test.cpp)
  target_link_libraries(
    wick_api_tests
    PRIVATE
      wick::http
      GTest::gtest_main
      httplib::httplib
      nlohmann_json::nlohmann_json
  )
  wick_set_project_warnings(wick_api_tests)

  include(GoogleTest)
  gtest_discover_tests(wick_tests)
  gtest_discover_tests(wick_api_tests TEST_PREFIX "api.")
endif()
