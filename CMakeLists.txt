cmake_minimum_required(VERSION 3.31)
project(grib-cpp VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# Options
option(GRIB_BUILD_TESTS "Build tests" ${PROJECT_IS_TOP_LEVEL})
option(GRIB_BUILD_EXAMPLES "Build examples" ${PROJECT_IS_TOP_LEVEL})
option(GRIB_BUILD_BENCHMARKS "Build Google Benchmark suite" OFF)
option(GRIB_BUILD_FUZZERS "Build libFuzzer targets (LLVM Clang only)" OFF)
option(GRIB_ENABLE_LTO "Enable Link Time Optimization" ${PROJECT_IS_TOP_LEVEL})
option(GRIB_NATIVE_ARCH "Use -march=native for CPU-specific tuning" OFF)
option(GRIB_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(GRIB_ENABLE_THREAD_SANITIZER "Enable ThreadSanitizer" OFF)
option(GRIB_ENABLE_COVERAGE "Enable code coverage instrumentation (gcov)" OFF)
option(GRIB_WARNINGS_AS_ERRORS "Treat compiler warnings as errors on grib targets" OFF)

# Guard incompatible sanitizer / fuzzer / benchmark combinations.
if(GRIB_ENABLE_SANITIZERS AND GRIB_ENABLE_THREAD_SANITIZER)
    message(FATAL_ERROR
        "GRIB_ENABLE_SANITIZERS (ASan/UBSan) and GRIB_ENABLE_THREAD_SANITIZER (TSan) are mutually exclusive")
endif()

if(GRIB_BUILD_FUZZERS)
    if(GRIB_ENABLE_THREAD_SANITIZER)
        message(FATAL_ERROR "GRIB_BUILD_FUZZERS cannot be combined with GRIB_ENABLE_THREAD_SANITIZER")
    endif()
    if(GRIB_BUILD_BENCHMARKS)
        message(FATAL_ERROR "GRIB_BUILD_FUZZERS cannot be combined with GRIB_BUILD_BENCHMARKS")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR MSVC)
        message(FATAL_ERROR
            "GRIB_BUILD_FUZZERS requires LLVM Clang (found ${CMAKE_CXX_COMPILER_ID})")
    endif()
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer,address,undefined")
    set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer,address,undefined")
    check_cxx_source_compiles("
        #include <cstddef>
        #include <cstdint>
        extern \"C\" int LLVMFuzzerTestOneInput(const std::uint8_t*, std::size_t) { return 0; }
    " GRIB_HAS_LIBFUZZER)
    cmake_pop_check_state()
    if(NOT GRIB_HAS_LIBFUZZER)
        message(FATAL_ERROR
            "GRIB_BUILD_FUZZERS requires compiler and runtime support for -fsanitize=fuzzer,address,undefined")
    endif()
endif()

# Target-scoped warning policy (avoids applying -Werror to third-party FetchContent projects).
function(grib_apply_warnings target)
    if(MSVC)
        if(GRIB_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(GRIB_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# Enable LTO if requested and supported (disabled under fuzzing/sanitizers).
if(GRIB_ENABLE_LTO AND NOT GRIB_BUILD_FUZZERS AND NOT GRIB_ENABLE_SANITIZERS AND NOT GRIB_ENABLE_THREAD_SANITIZER)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT LTO_SUPPORTED OUTPUT LTO_ERROR)
    if(LTO_SUPPORTED)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        message(STATUS "LTO enabled for Release builds")
    else()
        message(WARNING "LTO not supported: ${LTO_ERROR}")
    endif()
endif()

# Native CPU tuning is explicit; portable defaults preserve parent flags.
if(GRIB_NATIVE_ARCH AND NOT MSVC)
    add_compile_options($<$<CONFIG:Release>:-march=native>)
endif()

# Instrumentation options.
if(GRIB_BUILD_FUZZERS)
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=all)
    message(STATUS "libFuzzer instrumentation enabled (fuzzer-no-link + ASan + UBSan)")
elseif(GRIB_ENABLE_SANITIZERS)
    if(MSVC)
        add_compile_options(/fsanitize=address)
    else()
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
        add_link_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
    endif()
    message(STATUS "Sanitizers enabled (ASan + UBSan, -fno-sanitize-recover=all)")
elseif(GRIB_ENABLE_THREAD_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "GRIB_ENABLE_THREAD_SANITIZER is not supported with MSVC")
    endif()
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=thread -fno-sanitize-recover=all)
    message(STATUS "ThreadSanitizer enabled (TSan, -fno-sanitize-recover=all)")
endif()

# Code coverage support
if(GRIB_ENABLE_COVERAGE)
    add_compile_options(--coverage -fprofile-arcs -ftest-coverage)
    add_link_options(--coverage)
    message(STATUS "Code coverage enabled")
endif()

# Find dependencies
find_package(CURL 7.85 REQUIRED)

include(FetchContent)

# Glaze — JSON library (compile-time reflection, fast NDJSON parsing for ECMWF `.index`
# byte-range sidecars). License: MIT. Pinned via SHA-256 tarball for deterministic builds
# and offline FetchContent_Source_Dir staging.
FetchContent_Declare(
    glaze
    URL https://github.com/stephenberry/glaze/archive/refs/tags/v9.1.0.tar.gz
    URL_HASH SHA256=55f8a675397c505f9bee6c160e1c26b0085868f185d04d7a7727531fdbff4bd4
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(glaze)

# ECMWF ecCodes (Apache-2.0) — license-compatible C/C++ GRIB2 decoder.
# Built as a pinned, static, self-contained ExternalProject with MEMFS
# (definitions embedded into the archive so there is no runtime filesystem dependency).
# NCEPLIBS-g2c (LGPL-3.0) and wgrib2 are deliberately NOT used; see CONTRIBUTING.md.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildEccodes.cmake)

# Add subdirectories
add_subdirectory(src)

if(GRIB_BUILD_TESTS)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
        URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        EXCLUDE_FROM_ALL
    )
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
    enable_testing()
    add_subdirectory(tests)
endif()

if(GRIB_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

if(GRIB_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(GRIB_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

# Install targets (excluded for fuzzer-instrumented builds).
if(NOT GRIB_BUILD_FUZZERS)
    set(GRIB_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/grib")

    install(TARGETS grib_core grib_http grib_models grib_decode grib_api grib
        EXPORT gribTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(DIRECTORY include/grib DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/gribConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/gribConfig.cmake
        INSTALL_DESTINATION ${GRIB_INSTALL_CMAKEDIR}
    )
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/gribConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    export(EXPORT gribTargets
        FILE ${CMAKE_CURRENT_BINARY_DIR}/gribTargets.cmake
        NAMESPACE grib::
    )
    install(EXPORT gribTargets
        FILE gribTargets.cmake
        NAMESPACE grib::
        DESTINATION ${GRIB_INSTALL_CMAKEDIR}
    )
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/gribConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/gribConfigVersion.cmake
        DESTINATION ${GRIB_INSTALL_CMAKEDIR}
    )

    # Private decoder archives are required by installed static consumers.
    install(FILES ${ECCODES_LIB} ${ECCODES_MEMFS_LIB} ${LIBAEC_LIB} ${LIBAEC_SZ}
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/grib/vendor)
    install(FILES LICENSE.md NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/grib-cpp)
    ExternalProject_Get_Property(eccodes_ep SOURCE_DIR)
    install(FILES "${SOURCE_DIR}/LICENSE" "${SOURCE_DIR}/NOTICE"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/grib-cpp/eccodes)
    ExternalProject_Get_Property(libaec_ep SOURCE_DIR)
    install(FILES "${SOURCE_DIR}/LICENSE.txt"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/grib-cpp/libaec)
endif()
