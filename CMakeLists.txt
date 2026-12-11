cmake_minimum_required(VERSION 3.16)
project(tick128 VERSION 0.3.0 LANGUAGES CXX)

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

add_executable(tick_tests tests/test_slot_map.cpp)
target_link_libraries(tick_tests PRIVATE tick)

enable_testing()
add_test(NAME slot_map COMMAND tick_tests)
