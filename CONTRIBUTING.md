# Contributing to grib-cpp

Thanks for your interest in contributing. This guide covers the local
build flow, sanitizers, static analysis, fuzzing, consumer verification,
and PR conventions used in this repository. For security-vulnerability
reports, see [SECURITY.md](SECURITY.md) — do **not** open a public issue
for those.

## Dependency policy (read this first)

This project uses **ECMWF ecCodes 2.50.0** (Apache-2.0) and **libaec 1.1.8**
(BSD-2-Clause), built from SHA-256-verified source archives as static
ExternalProjects with `ENABLE_MEMFS=ON` and offline `ecbuild 3.16.0` staging.

**NCEPLIBS-g2c is LGPL-3.0 and MUST NOT be added.** It would impose
relink / corresponding-source obligations on every downstream consumer of
this MIT, statically-linked SDK. `wgrib2` is also off-limits (mixed/GNU
licensing, CLI-first). Do not introduce either, and do not add
`aws-sdk-cpp` — anonymous public S3 buckets need no request signing, so
plain libcurl `CURLOPT_RANGE` is sufficient.

## Getting started

```bash
git clone https://github.com/Reddimus/grib-cpp.git
cd grib-cpp

# Ubuntu 24.04 dependencies (python3 is build-only for ecCodes MEMFS).
# Note: Ubuntu 24.04's stock apt `cmake` is 3.28.3; install CMake 3.31+
# (e.g. from the Kitware APT repository or official release tarball).
sudo apt install -y build-essential ninja-build clang-format-18 \
    clang-tidy-18 python3 doxygen libcurl4-openssl-dev \
    libopenjp2-7-dev libpng-dev zlib1g-dev

# macOS dependencies.
brew install cmake ninja llvm@18 doxygen curl openjpeg libpng

make build      # CMake configure + Release build (also builds ecCodes + libaec)
make test       # Run unit, property, and fuzz-corpus tests (ctest)
```

The first build compiles ecCodes 2.50.0 and libaec 1.1.8 once and caches
them inside `build/`.

## Windows 11 and Ubuntu on WSL

Run these commands from the repository root. Each platform needs its own build directory.

### Windows 11 or later (x64)

Install Visual Studio 2022 17.14+ with **Desktop development with C++**, Git for Windows, Python 3,
Ninja and CMake 3.31+. From Start, open **x64 Native Tools Command Prompt
for VS 2022** and run `powershell -NoProfile`. Check that `$env:VSCMD_ARG_TGT_ARCH`
prints `x64` and `cl` reports version 19.44 or newer for x64.
If `cmake --version` selects an older bundled copy, put the newer CMake
`bin` directory first on `PATH` in that shell. Set `$env:VCPKG_ROOT` to a
[bootstrapped vcpkg checkout](https://learn.microsoft.com/vcpkg/get_started/get-started).
CMake installs dependencies from `vcpkg.json` on the first configure.
Choose a short checkout path without spaces, such as `C:\src\grib-cpp`.
ecBuild uses Git Bash to process Windows paths. For a portable Git install,
pass `"-DGRIB_BASH_EXECUTABLE=D:/PortableGit/bin/bash.exe"` to CMake.

```powershell
cmake -S . -B build-windows -G Ninja -DCMAKE_BUILD_TYPE=Release `
  "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows -DGRIB_ENABLE_LTO=OFF
cmake --build build-windows --parallel 4
ctest --test-dir build-windows --output-on-failure --no-tests=error --parallel 4
```

### Ubuntu on WSL 2

Use Ubuntu 24.04 or 26.04 with GCC 13+ and CMake 3.31+. Clone with Linux Git
under `~/src` and run the commands in Ubuntu.
Ubuntu 24.04 ships CMake 3.28, so the commands below install a newer copy with pipx.

```bash
sudo apt update
sudo apt install build-essential git cmake ninja-build pkg-config python3 pipx \
  libcurl4-openssl-dev libopenjp2-7-dev libpng-dev zlib1g-dev
. /etc/os-release
if [ "$VERSION_ID" = "24.04" ]; then
  pipx install 'cmake>=3.31'
  export PATH="$HOME/.local/bin:$PATH"
fi
cmake -S . -B build-wsl -G Ninja -DCMAKE_BUILD_TYPE=Release -DGRIB_ENABLE_LTO=OFF
cmake --build build-wsl --parallel 4
ctest --test-dir build-wsl --output-on-failure --no-tests=error --parallel 4
```

## Development workflow

```bash
make debug          # Separate Debug build in build-debug/
make test           # Run unit, property, and corpus replay tests
make lint           # clang-format --dry-run + cpp_auto_audit.py
make format         # Apply clang-format in place
make tidy           # Run clang-tidy on src/ and examples/
make docs           # Build Doxygen API docs (WARN_AS_ERROR=FAIL_ON_WARNINGS)
make bench          # Build and dry-run Google Benchmark suite
make consumers      # Verify relocated install + FetchContent consumers
make coverage       # lcov coverage report (Debug build)
make clean          # Remove all build directories and docs/html
```

Always run `make pre-commit` and `make lint-md` before opening a PR — CI
gates on `clang-format-18`, `cpp_auto_audit.py`, `clang-tidy`, Doxygen,
and `markdownlint-cli2`.

## Sanitizers & static analysis

### ASan + UBSan (strict non-recovering)

```bash
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DGRIB_ENABLE_SANITIZERS=ON -DGRIB_WARNINGS_AS_ERRORS=ON
cmake --build build-asan
ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:halt_on_error=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
    ctest --test-dir build-asan --output-on-failure --no-tests=error --parallel 4
```

### ThreadSanitizer (TSan)

```bash
cmake -S . -B build-tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DGRIB_ENABLE_THREAD_SANITIZER=ON -DGRIB_WARNINGS_AS_ERRORS=ON
cmake --build build-tsan
TSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-tsan --output-on-failure --no-tests=error --parallel 4
```

### `clang-tidy`

```bash
make tidy CLANG_TIDY=clang-tidy-18
```

## libFuzzer workflow (LLVM Clang only)

`GRIB_BUILD_FUZZERS=ON` requires upstream LLVM Clang (not AppleClang, GCC,
or MSVC) and is mutually exclusive with TSan, benchmarks, and installation.
Run exploration into a scratch directory so mutated artifacts never pollute
the committed corpus under `tests/fuzz/corpus/`:

```bash
# On macOS use Homebrew LLVM, e.g. $(brew --prefix llvm)/bin/clang++
cmake -S . -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_C_COMPILER=clang-19 \
    -DGRIB_BUILD_FUZZERS=ON -DGRIB_BUILD_TESTS=OFF -DGRIB_BUILD_EXAMPLES=OFF
cmake --build build-fuzz

# Deterministic corpus replay (same command as CI):
./build-fuzz/tests/fuzz/fuzz_grib_handle -runs=0 \
    tests/fixtures/sample_2t.grib2 tests/fuzz/corpus/grib_handle/*
./build-fuzz/tests/fuzz/fuzz_grib_sidecar -runs=0 \
    tests/fuzz/corpus/grib_sidecar/*

# Bounded exploratory fuzzing in a temporary scratch directory:
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
mkdir -p "$scratch/handle" "$scratch/sidecar"
./build-fuzz/tests/fuzz/fuzz_grib_handle "$scratch/handle" \
    tests/fuzz/corpus/grib_handle -artifact_prefix="$scratch/" -runs=2000 -max_len=4096
./build-fuzz/tests/fuzz/fuzz_grib_sidecar "$scratch/sidecar" \
    tests/fuzz/corpus/grib_sidecar -artifact_prefix="$scratch/" -runs=2000 -max_len=4096
```

If fuzzing finds a regression input, minimize it (`-minimize_crash=1`),
commit the minimal file under `tests/fuzz/corpus/`, and verify
`grib_fuzz_corpus_test` passes under ASan + UBSan.

## Consumer verification

Run `make consumers` whenever changing `CMakeLists.txt`,
`cmake/BuildEccodes.cmake`, `cmake/gribConfig.cmake.in`, or public headers.
It verifies:

- Installing to a prefix and moving it to a relocated directory works without
  referencing the original build tree.
- Private vendor archives (`libeccodes.a`, `libeccodes_memfs.a`, `libaec.a`,
  `libsz.a`) and upstream licenses are shipped in the install prefix.
- Neither `<eccodes.h>` nor Glaze/GoogleTest headers leak into installed
  include paths or consumer `compile_commands.json`.
- Both `find_package(grib CONFIG REQUIRED)` and `FetchContent` consumers
  decode `tests/fixtures/sample_2t.grib2` cleanly.

## Code style

- **C++23**: `std::expected<T, Error>` for all fallible operations; never
  unwind exceptions through libcurl or ecCodes C callbacks.
- **Explicit local types**: no bare local `auto` (enforced by
  `tools/cpp_auto_audit.py`; structured bindings, lambda closures, and
  iterator helpers are permitted).
- **Formatting**: `.clang-format` (LLVM base, tabs, 100 columns). Run
  `make format` before committing.
- **Zero 6-line duplicate blocks** in `src/` and `include/`: factor shared
  helpers cleanly.
- **Sidecar separation**: parse NOMADS `.idx` (plain text) and ECMWF `.index`
  (NDJSON via Glaze `glz::generic_u64`) strictly separately; never mix their
  parameter vocabularies.
- **Private decoder boundary**: `<eccodes.h>` is included only inside
  `src/decode/handle.cpp`, never in `include/grib/`.

## PR conventions

- Branch names: `feat/...`, `fix/...`, `docs/...`, `chore/...`,
  `test/...`, `build/...`, `ci/...`, `refactor/...`.
- Commit messages follow [Conventional Commits](https://www.conventionalcommits.org/).
- Squash and delete branch on merge.
- Update `CHANGELOG.md` under `## [Unreleased]` for any user-visible change.
- Keep all CI checks green (Linux x86_64/ARM64, macOS, Windows manifest,
  `clang-tidy`, ASan+UBSan, TSan, libFuzzer replay, benchmarks, Doxygen,
  and markdown-lint).

## Release process

```bash
# 1. Update CMakeLists.txt VERSION, docs/Doxyfile, packaging manifests, and CHANGELOG.md.
# 2. Merge release preparation through a passing PR.
# 3. On verified main: git tag -s vX.Y.Z -m "Release vX.Y.Z"
# 4. git push origin vX.Y.Z   # release.yml publishes the GitHub Release
```

`release.yml` hard-fails if the tag does not match `project(grib-cpp VERSION ...)`.

## License

By contributing, you agree your changes are licensed under the MIT
license that covers this repository.
