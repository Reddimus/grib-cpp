# libFuzzer targets (LLVM Clang only; guarded in root CMakeLists.txt).

function(grib_add_fuzzer target source)
    add_executable(${target} ${source} fuzz_targets.cpp)
    target_link_libraries(${target} PRIVATE grib::grib)
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
    grib_apply_warnings(${target})
endfunction()

grib_add_fuzzer(fuzz_grib_handle fuzz_grib_handle.cpp)
grib_add_fuzzer(fuzz_grib_sidecar fuzz_grib_sidecar.cpp)
