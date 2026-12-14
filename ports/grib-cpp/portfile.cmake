# vcpkg overlay port for grib-cpp.
# Stages all FetchContent and ExternalProject source archives offline via
# vcpkg_from_github so configure and build make zero network requests.

vcpkg_check_linkage(ONLY_STATIC_LIBRARY)
set(VCPKG_BUILD_TYPE release)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO Reddimus/grib-cpp
    REF "v${VERSION}"
    SHA512 584f6a9779e66e0efdc346631323adfd6c96761196c1b15c78d599435051e034c80bd21019381dbe49b4449db648dac7582493ef911845493fa8e88b7048d68f
    HEAD_REF main
)

vcpkg_from_github(
    OUT_SOURCE_PATH GLAZE_SOURCE_DIR
    REPO stephenberry/glaze
    REF "v9.1.0"
    SHA512 220c4648ffe06959f3a524df632f972c92c5cf419edf5e71b17201b49bda339730cb3c33b8d07b042c4e7917c1d221d212e7ca640dc1f666acf8b4138a6e3f7d
)

vcpkg_from_github(
    OUT_SOURCE_PATH ECCODES_SOURCE_DIR
    REPO ecmwf/eccodes
    REF "2.50.0"
    SHA512 a07195c58c0b094ac9453315808bd420e77b80f8ca0d90b29322ae543a173ff1a58063dc226cff9f6a16a05b9e77c72c4f7bca20cdf9f3a493886a44b9e86af5
)

vcpkg_from_github(
    OUT_SOURCE_PATH LIBAEC_SOURCE_DIR
    REPO MathisRosenhauer/libaec
    REF "v1.1.8"
    SHA512 c3e49f2bb1210871f70617297177e093d9026289a23beedc01da4ebeba97e690daa075111538ad3399b59bf0e160f542e4794a2dad7f8a49e5cef16bc2524f97
)

vcpkg_from_github(
    OUT_SOURCE_PATH ECBUILD_SOURCE_DIR
    REPO ecmwf/ecbuild
    REF "3.16.0"
    SHA512 937f3777acdd1890069e9d7b3d51e9bb24ce26e7180433bd74be4790772e393af98907fbeae34dbec9f2f2410acb35211e93c63807ed6c57539c192c7d3e4180
)

vcpkg_find_acquire_program(PYTHON3)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DGRIB_BUILD_TESTS=OFF
        -DGRIB_BUILD_EXAMPLES=OFF
        -DGRIB_BUILD_BENCHMARKS=OFF
        -DGRIB_BUILD_FUZZERS=OFF
        -DGRIB_ENABLE_LTO=OFF
        -DFETCHCONTENT_FULLY_DISCONNECTED=ON
        "-DFETCHCONTENT_SOURCE_DIR_GLAZE=${GLAZE_SOURCE_DIR}"
        "-DFETCHCONTENT_SOURCE_DIR_ECCODES=${ECCODES_SOURCE_DIR}"
        "-DFETCHCONTENT_SOURCE_DIR_LIBAEC=${LIBAEC_SOURCE_DIR}"
        "-DFETCHCONTENT_SOURCE_DIR_ECBUILD=${ECBUILD_SOURCE_DIR}"
        "-DPython3_EXECUTABLE=${PYTHON3}"
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME grib CONFIG_PATH lib/cmake/grib)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/share")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/lib/grib/vendor")

vcpkg_install_copyright(
    FILE_LIST
        "${SOURCE_PATH}/LICENSE.md"
        "${SOURCE_PATH}/NOTICE"
        "${ECCODES_SOURCE_DIR}/LICENSE"
        "${ECCODES_SOURCE_DIR}/NOTICE"
        "${LIBAEC_SOURCE_DIR}/LICENSE.txt"
)
