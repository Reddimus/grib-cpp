# Deterministic offline tests (ctest). Sidecar and property tests need no network;
# handle and corpus tests decode committed NOAA/regression GRIB2 fixtures.

set(GRIB_FIXTURES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set(GRIB_FUZZ_CORPUS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus")

add_executable(grib_sidecar_test sidecar_test.cpp)
target_link_libraries(grib_sidecar_test PRIVATE gtest_main grib)
grib_apply_warnings(grib_sidecar_test)
add_test(NAME grib_sidecar_test COMMAND grib_sidecar_test)
set_tests_properties(grib_sidecar_test PROPERTIES TIMEOUT 30)

add_executable(grib_handle_test handle_test.cpp)
target_link_libraries(grib_handle_test PRIVATE gtest_main grib)
target_compile_definitions(grib_handle_test PRIVATE
	GRIB_FIXTURES_DIR="${GRIB_FIXTURES_DIR}"
	GRIB_FUZZ_CORPUS_DIR="${GRIB_FUZZ_CORPUS_DIR}")
grib_apply_warnings(grib_handle_test)
add_test(NAME grib_handle_test COMMAND grib_handle_test)
set_tests_properties(grib_handle_test PROPERTIES TIMEOUT 30)

add_executable(grib_http_test http_test.cpp)
target_link_libraries(grib_http_test PRIVATE gtest_main grib)
if(WIN32)
	target_link_libraries(grib_http_test PRIVATE ws2_32)
endif()
grib_apply_warnings(grib_http_test)
add_test(NAME grib_http_test COMMAND grib_http_test)
set_tests_properties(grib_http_test PROPERTIES TIMEOUT 30)

add_executable(grib_property_test property_test.cpp)
target_link_libraries(grib_property_test PRIVATE gtest_main grib)
grib_apply_warnings(grib_property_test)
add_test(NAME grib_property_test COMMAND grib_property_test)

add_executable(grib_fuzz_corpus_test
	fuzz_corpus_test.cpp
	fuzz/fuzz_targets.cpp)
target_link_libraries(grib_fuzz_corpus_test PRIVATE gtest_main grib)
target_compile_definitions(grib_fuzz_corpus_test PRIVATE
	GRIB_FIXTURES_DIR="${GRIB_FIXTURES_DIR}"
	GRIB_FUZZ_CORPUS_DIR="${GRIB_FUZZ_CORPUS_DIR}")
grib_apply_warnings(grib_fuzz_corpus_test)
add_test(NAME grib_fuzz_corpus_test COMMAND grib_fuzz_corpus_test)
set_tests_properties(grib_fuzz_corpus_test PROPERTIES TIMEOUT 30)
