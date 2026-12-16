cmake_minimum_required(VERSION 3.16)
project(tick128 VERSION 1.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(tick INTERFACE)
target_include_directories(tick INTERFACE include)
if(MSVC)
  target_compile_options(tick INTERFACE /W4 /WX)
else()
  target_compile_options(tick INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

add_executable(tick_bench src/bench.cpp)
target_link_libraries(tick_bench PRIVATE tick)

# Same benchmark with the auto-vectorizer off, to split the SoA gain into
# "layout" and "vectorized loops" (README, third arm).
if(NOT MSVC)
  add_executable(tick_bench_novec src/bench.cpp)
  target_link_libraries(tick_bench_novec PRIVATE tick)
  target_compile_options(tick_bench_novec PRIVATE -fno-tree-vectorize)
endif()

# Same benchmark with 32-byte AVX2 vectors instead of the default 16-byte SSE2, to test the
# README's memory-bound reading: wider SIMD should help the cache-resident small size and do
# little at the large size. FMA stays off so every arm computes the same floats.
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-mavx2 TICK_HAS_AVX2)
if(NOT MSVC AND TICK_HAS_AVX2)
  add_executable(tick_bench_avx2 src/bench.cpp)
  target_link_libraries(tick_bench_avx2 PRIVATE tick)
  target_compile_options(tick_bench_avx2 PRIVATE -mavx2 -mno-fma)
endif()

add_executable(tick_tests tests/test_slot_map.cpp)
target_link_libraries(tick_tests PRIVATE tick)

enable_testing()
add_test(NAME slot_map COMMAND tick_tests)
