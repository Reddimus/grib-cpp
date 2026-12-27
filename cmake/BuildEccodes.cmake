# Pinned static decoder and embedded definitions, isolated from the SDK export graph.
# Keep libaec/ecCodes licenses with redistributed archives. Build hosts need Python.
# Supports offline staging via FETCHCONTENT_SOURCE_DIR_{ECCODES,LIBAEC,ECBUILD}.

include(ExternalProject)
include(ProcessorCount)
set(_grib_ep_jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
if(NOT _grib_ep_jobs MATCHES "^[1-9][0-9]*$")
    ProcessorCount(_grib_ep_jobs)
    if(NOT _grib_ep_jobs OR _grib_ep_jobs LESS 1)
        set(_grib_ep_jobs 2)
    endif()
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PNG REQUIRED)

set(ECCODES_VERSION 2.50.0)
set(ECCODES_SHA256  f78321e45f3bc7d1ba95ba3efaab2e3cc78ca2a97eefdaae5a85026e06c162c9)
set(ECCODES_PREFIX  ${CMAKE_CURRENT_BINARY_DIR}/eccodes-prefix)
set(ECCODES_INCLUDE ${ECCODES_PREFIX}/include)

set(ECBUILD_VERSION 3.16.0)
set(ECBUILD_SHA256  69442e80ea6b221c56083ad51cc88596524cef9d59df5ff47148517eeeb1d55f)

set(LIBAEC_VERSION 1.1.8)
set(LIBAEC_SHA256  7f99d00fdc3217de5204f40a1eb35ba24b7efac4321df5ed1967f0c34f486c09)
set(LIBAEC_PREFIX  ${CMAKE_CURRENT_BINARY_DIR}/libaec-prefix)

if(MSVC)
    set(ECCODES_LIB_NAME       eccodes.lib)
    set(ECCODES_MEMFS_LIB_NAME eccodes_memfs.lib)
    set(LIBAEC_LIB_NAME        aec-static.lib)
    set(LIBAEC_SZ_NAME         szip-static.lib)
else()
    set(ECCODES_LIB_NAME       libeccodes.a)
    set(ECCODES_MEMFS_LIB_NAME libeccodes_memfs.a)
    set(LIBAEC_LIB_NAME        libaec.a)
    set(LIBAEC_SZ_NAME         libsz.a)
endif()

set(ECCODES_LIB       ${ECCODES_PREFIX}/lib/${ECCODES_LIB_NAME})
# ENABLE_MEMFS=ON + static emits a SECOND archive holding the embedded
# GRIB definition tree; libeccodes has `U codes_memfs_exists` resolved
# only by this one. It must be on the link line too.
set(ECCODES_MEMFS_LIB ${ECCODES_PREFIX}/lib/${ECCODES_MEMFS_LIB_NAME})
set(LIBAEC_LIB        ${LIBAEC_PREFIX}/lib/${LIBAEC_LIB_NAME})
set(LIBAEC_SZ         ${LIBAEC_PREFIX}/lib/${LIBAEC_SZ_NAME})

# JPEG2000 (DRT 5.40) decompressor; PNG (DRT 5.41) is resolved via PNG::PNG above.
find_package(OpenJPEG CONFIG QUIET)
if(TARGET openjp2)
    set(GRIB_OPENJP2_DEP openjp2)
else()
    find_library(OPENJP2_LIB NAMES openjp2 libopenjp2)
    if(NOT OPENJP2_LIB)
        message(FATAL_ERROR
            "grib-cpp: missing OpenJPEG dev lib. Install libopenjp2-7-dev (or brew install openjpeg).")
    endif()
    set(GRIB_OPENJP2_DEP "${OPENJP2_LIB}")
endif()

if(DEFINED Python3_EXECUTABLE AND EXISTS "${Python3_EXECUTABLE}")
    set(PYTHON3_FOR_MEMFS "${Python3_EXECUTABLE}")
else()
    find_program(PYTHON3_FOR_MEMFS NAMES python3 python REQUIRED)
endif()

# Common CMake args forwarded into child ExternalProjects so compilers, macOS SDKs,
# and parent prefix paths (including vcpkg_installed) stay aligned.
set(_grib_ep_common_args
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
)
if(CMAKE_C_COMPILER)
    list(APPEND _grib_ep_common_args -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER})
endif()
# ExternalProject configures separate build trees, so pass on the parent's launchers.
foreach(_lang IN ITEMS C CXX)
    if(DEFINED CMAKE_${_lang}_COMPILER_LAUNCHER)
        string(REPLACE ";" "|" _launcher "${CMAKE_${_lang}_COMPILER_LAUNCHER}")
        list(APPEND _grib_ep_common_args "-DCMAKE_${_lang}_COMPILER_LAUNCHER=${_launcher}")
    endif()
endforeach()
if(CMAKE_OSX_SYSROOT)
    list(APPEND _grib_ep_common_args -DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT})
endif()
if(CMAKE_OSX_ARCHITECTURES)
    string(REPLACE ";" "|" _grib_osx_arch "${CMAKE_OSX_ARCHITECTURES}")
    list(APPEND _grib_ep_common_args -DCMAKE_OSX_ARCHITECTURES=${_grib_osx_arch})
endif()
if(CMAKE_TOOLCHAIN_FILE)
    list(APPEND _grib_ep_common_args -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE})
    if(DEFINED VCPKG_TARGET_TRIPLET)
        list(APPEND _grib_ep_common_args
            -DVCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET}
            -DVCPKG_MANIFEST_MODE=OFF
        )
    endif()
endif()

# --- ecbuild (build-only CMake macros required by ecCodes, staged offline) ---
if(FETCHCONTENT_SOURCE_DIR_ECBUILD)
    set(ECBUILD_SOURCE_DIR "${FETCHCONTENT_SOURCE_DIR_ECBUILD}")
    add_custom_target(ecbuild_ep)
else()
    set(ECBUILD_SOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/ecbuild-src")
    ExternalProject_Add(ecbuild_ep
        URL https://github.com/ecmwf/ecbuild/archive/refs/tags/${ECBUILD_VERSION}.tar.gz
        URL_HASH SHA256=${ECBUILD_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_DIR ${ECBUILD_SOURCE_DIR}
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND ""
    )
endif()

# --- libaec (CCSDS/AEC, DRT 5.42) — pinned, static, with CMake config ---
if(FETCHCONTENT_SOURCE_DIR_LIBAEC)
    set(_libaec_download_args
        SOURCE_DIR "${FETCHCONTENT_SOURCE_DIR_LIBAEC}"
        DOWNLOAD_COMMAND ""
        UPDATE_COMMAND ""
    )
else()
    set(_libaec_download_args
        URL https://github.com/MathisRosenhauer/libaec/archive/refs/tags/v${LIBAEC_VERSION}.tar.gz
        URL_HASH SHA256=${LIBAEC_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
endif()

ExternalProject_Add(libaec_ep
    ${_libaec_download_args}
    LIST_SEPARATOR |
    CMAKE_ARGS
        ${_grib_ep_common_args}
        -DCMAKE_INSTALL_PREFIX=${LIBAEC_PREFIX}
        -DCMAKE_INSTALL_LIBDIR=lib
        -DBUILD_SHARED_LIBS=OFF
        -DBUILD_STATIC_LIBS=ON
        -DBUILD_TESTING=OFF
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --parallel ${_grib_ep_jobs}
    INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config Release
    BUILD_BYPRODUCTS ${LIBAEC_LIB} ${LIBAEC_SZ}
)

# --- ecCodes ---
if(FETCHCONTENT_SOURCE_DIR_ECCODES)
    set(_eccodes_download_args
        SOURCE_DIR "${FETCHCONTENT_SOURCE_DIR_ECCODES}"
        DOWNLOAD_COMMAND ""
        UPDATE_COMMAND ""
    )
else()
    set(_eccodes_download_args
        URL https://github.com/ecmwf/eccodes/archive/refs/tags/${ECCODES_VERSION}.tar.gz
        URL_HASH SHA256=${ECCODES_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
endif()

set(_eccodes_prefix_paths "${LIBAEC_PREFIX}")
if(CMAKE_PREFIX_PATH)
    list(APPEND _eccodes_prefix_paths ${CMAKE_PREFIX_PATH})
endif()
string(REPLACE ";" "|" _eccodes_prefix_path_str "${_eccodes_prefix_paths}")

set(_eccodes_extra_args)
if(NOT WIN32)
    list(APPEND _eccodes_extra_args -DENABLE_ECCODES_THREADS=ON)
elseif(CMAKE_HOST_WIN32)
    # ecBuild runs a Windows-path script. The bash.exe in System32 starts WSL
    # and cannot open that path. Use the shell shipped with Git for Windows.
    find_package(Git QUIET)
    get_filename_component(_grib_git_dir "${GIT_EXECUTABLE}" DIRECTORY)
    find_program(GRIB_BASH_EXECUTABLE NAMES bash
        HINTS "${_grib_git_dir}/../bin" "${_grib_git_dir}/../../bin"
              "$ENV{ProgramFiles}/Git/bin" "$ENV{LOCALAPPDATA}/Programs/Git/bin"
        NO_DEFAULT_PATH
        DOC "Git for Windows bash.exe used by ecBuild"
    )
    if(NOT GRIB_BASH_EXECUTABLE)
        message(FATAL_ERROR "Install Git for Windows or set GRIB_BASH_EXECUTABLE to its bin/bash.exe")
    endif()
    list(APPEND _eccodes_extra_args "-DBASH_EXE:FILEPATH=${GRIB_BASH_EXECUTABLE}")
endif()

ExternalProject_Add(eccodes_ep
    ${_eccodes_download_args}
    PATCH_COMMAND ${PYTHON3_FOR_MEMFS} ${PROJECT_SOURCE_DIR}/tools/patch_eccodes.py <SOURCE_DIR>
    DEPENDS libaec_ep ecbuild_ep
    LIST_SEPARATOR |
    CMAKE_ARGS
        ${_grib_ep_common_args}
        -DCMAKE_INSTALL_PREFIX=${ECCODES_PREFIX}
        -DCMAKE_INSTALL_LIBDIR=lib
        -DCMAKE_PREFIX_PATH=${_eccodes_prefix_path_str}
        -Decbuild_DIR=${ECBUILD_SOURCE_DIR}/cmake
        -DBUILD_SHARED_LIBS=OFF
        -DENABLE_MEMFS=ON
        -DENABLE_INSTALL_ECCODES_DEFINITIONS=OFF
        -DENABLE_INSTALL_ECCODES_SAMPLES=OFF
        -DENABLE_FORTRAN=OFF
        -DENABLE_NETCDF=OFF
        -DENABLE_PYTHON=OFF
        -DENABLE_BUILD_TOOLS=OFF
        -DENABLE_EXAMPLES=OFF
        -DENABLE_TESTS=OFF
        -DENABLE_PKGCONFIG=OFF
        -DENABLE_PRODUCT_BUFR=OFF
        -DENABLE_JPG=ON
        -DENABLE_JPG_LIBOPENJPEG=ON
        -DENABLE_JPG_LIBJASPER=OFF
        -DENABLE_PNG=ON
        -DENABLE_AEC=ON
        -DENABLE_USE_SHARED_LIB_AEC=OFF
        -DPython3_EXECUTABLE=${PYTHON3_FOR_MEMFS}
        -DPYTHON_EXECUTABLE=${PYTHON3_FOR_MEMFS}
        ${_eccodes_extra_args}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --target eccodes eccodes_memfs --parallel ${_grib_ep_jobs}
    INSTALL_COMMAND ${CMAKE_COMMAND} --install <BINARY_DIR> --config Release
    BUILD_BYPRODUCTS ${ECCODES_LIB} ${ECCODES_MEMFS_LIB}
)

# The private decoder include directory is populated by the external build.
file(MAKE_DIRECTORY ${ECCODES_INCLUDE})

# INTERFACE imported lib (no IMPORTED_LOCATION) so libeccodes appears
# exactly once, bracketed with libeccodes_memfs inside a linker group on GNU ld:
# libeccodes needs codes_memfs_exists (in memfs) and memfs's per-chunk objects
# cross-reference each other. Apple ld and MSVC link.exe omit GNU group flags.
add_library(grib_eccodes INTERFACE IMPORTED GLOBAL)
set_target_properties(grib_eccodes PROPERTIES
    INTERFACE_LINK_LIBRARIES
        "$<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<NOT:$<PLATFORM_ID:Windows>>>:-Wl,--start-group>;${ECCODES_LIB};${ECCODES_MEMFS_LIB};$<$<AND:$<NOT:$<PLATFORM_ID:Darwin>>,$<NOT:$<PLATFORM_ID:Windows>>>:-Wl,--end-group>;${GRIB_OPENJP2_DEP};PNG::PNG;${LIBAEC_LIB};${LIBAEC_SZ};ZLIB::ZLIB;Threads::Threads;$<$<NOT:$<PLATFORM_ID:Windows>>:m>;${CMAKE_DL_LIBS}"
)
add_dependencies(grib_eccodes eccodes_ep)
