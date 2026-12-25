cmake_minimum_required(VERSION 3.25)
project(LVCE VERSION 0.1.0 DESCRIPTION "Live Voice Coding Environment" LANGUAGES CXX)

# C++23 is required; never fall back to an older standard.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
  message(FATAL_ERROR "LVCE requires GCC >= 13 (found ${CMAKE_CXX_COMPILER_VERSION})")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 17)
  message(FATAL_ERROR "LVCE requires Clang >= 17 (found ${CMAKE_CXX_COMPILER_VERSION})")
endif()

option(LVCE_BUILD_TESTS "Build unit tests" ON)
option(LVCE_BUILD_TOOLS "Build prototype/diagnostic tools" ON)
option(LVCE_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(LVCE_BUILD_GUI "Build the desktop application if Qt 6 is found" ON)

include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
  #include <expected>
  int main() { std::expected<int,int> e{1}; return *e - 1; }"
  LVCE_HAVE_STD_EXPECTED)
message(STATUS "std::expected available: ${LVCE_HAVE_STD_EXPECTED}")

# Shared warning/option interface target.
add_library(lvce_options INTERFACE)
if(MSVC)
  target_compile_options(lvce_options INTERFACE /W4 /permissive- /utf-8
    $<$<BOOL:${LVCE_WARNINGS_AS_ERRORS}>:/WX>)
else()
  target_compile_options(lvce_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    $<$<BOOL:${LVCE_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

add_subdirectory(src)

if(LVCE_BUILD_TESTS)
  enable_testing()
endif()

if(LVCE_BUILD_GUI)
  add_subdirectory(gui)
endif()

if(LVCE_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(LVCE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
