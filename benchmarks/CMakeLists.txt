include(FetchContent)

FetchContent_Declare(
    googlebenchmark
    URL https://github.com/google/benchmark/archive/refs/tags/v1.10.0.tar.gz
    URL_HASH SHA256=acc5c7c0fbed855c4aaa2d7c3c36fb82b0c15c28f4e151e3f679c2fc0aa404af
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL
)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googlebenchmark)

add_executable(grib_bench
    grib_bench.cpp
    alloc_counter.cpp
)
set_target_properties(grib_bench PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE)
target_link_libraries(grib_bench PRIVATE grib::grib benchmark::benchmark_main)
target_compile_features(grib_bench PRIVATE cxx_std_23)
target_compile_definitions(grib_bench PRIVATE
    GRIB_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
)
grib_apply_warnings(grib_bench)
