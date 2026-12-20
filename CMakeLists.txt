cmake_minimum_required(VERSION 3.20)
project(relational_query_engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RQE_ENABLE_SANITIZERS "Enable address/undefined sanitizers" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(SQLite3 REQUIRED)

add_library(rqe_headers INTERFACE)
target_include_directories(rqe_headers INTERFACE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(rqe_headers INTERFACE SQLite3::SQLite3)

function(rqe_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(RQE_ENABLE_SANITIZERS AND NOT MSVC)
    target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=address,undefined)
  endif()
endfunction()

add_executable(rqe_demo src/tools/demo.cpp)
target_link_libraries(rqe_demo PRIVATE rqe_headers)
rqe_set_warnings(rqe_demo)

add_executable(rqe_correctness src/tools/correctness.cpp)
target_link_libraries(rqe_correctness PRIVATE rqe_headers)
rqe_set_warnings(rqe_correctness)

add_executable(rqe_benchmark src/tools/benchmark.cpp)
target_link_libraries(rqe_benchmark PRIVATE rqe_headers)
rqe_set_warnings(rqe_benchmark)

add_executable(rqe_test_operators tests/test_operators.cpp)
target_link_libraries(rqe_test_operators PRIVATE rqe_headers)
rqe_set_warnings(rqe_test_operators)

enable_testing()
add_test(NAME operators COMMAND rqe_test_operators)
add_test(NAME correctness COMMAND rqe_correctness --json ${CMAKE_BINARY_DIR}/validation_summary.json)
add_test(NAME benchmark_smoke COMMAND rqe_benchmark --smoke --output ${CMAKE_BINARY_DIR}/benchmark_smoke.txt)

set_tests_properties(correctness PROPERTIES LABELS "correctness")
set_tests_properties(benchmark_smoke PROPERTIES LABELS "benchmark")
