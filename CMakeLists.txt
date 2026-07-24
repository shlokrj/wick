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

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Sanitizers)

add_library(
  rune_core
  STATIC
    src/collection.cpp
    src/vector/distance.cpp
    src/vector/validation.cpp
)
add_library(rune::core ALIAS rune_core)

target_include_directories(
  rune_core
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
)

rune_set_project_warnings(rune_core)
rune_enable_sanitizers(rune_core)

add_executable(rune src/main.cpp)
target_link_libraries(rune PRIVATE rune::core)

include(CTest)

if(BUILD_TESTING)
  include(FetchContent)

  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.16.0
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(googletest)

  add_executable(
    rune_tests
    tests/collection_test.cpp
    tests/distance_test.cpp
    tests/validation_test.cpp
    tests/version_test.cpp
  )
  target_link_libraries(rune_tests PRIVATE rune::core GTest::gtest_main)

  include(GoogleTest)
  gtest_discover_tests(rune_tests)
endif()
