# Changelog

All notable changes to **grib-cpp** are recorded here. The format
follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
the project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.3.1] - 2026-12-26

### Fixed

- Use Git Bash for the native Windows ecCodes build when WSL also supplies
  a `bash.exe` launcher.
- Limited discarded HTTP redirect bodies to 1 MiB total per request, separate
  from `max_response_bytes`, so small `get_range()` calls accept valid redirects.
  Status lines containing colons no longer create synthetic headers.
- Prevented HTTPS requests from following redirects to HTTP.
- Normalized GRIB2 bitmap-masked and complex-packing embedded missing values
  (`missingValueManagementUsed != 0`, DRT 5.2/5.3) collision-safely via
  two-sentinel handle-clone disambiguation so valid physical values equal to
  `missingValue` (e.g. `9999.0`) are preserved while true missing cells become
  quiet `NaN` in `GribHandle::values()` and `ErrorCode::DecodeError` in
  `GribHandle::nearest()`, backed by a new DRT 5.2 corpus fixture
  (`16_complex_missing_2x2.grib2`).
- Rejected zero-length (`_length == 0`) and negative-zero (`-0.0`) byte ranges
  in `parse_ecmwf_index()` so corrupt ECMWF `.index` entries cannot silently
  trigger open-ended EOF range requests.
- Matched complete NOMADS ensemble fields, including [wgrib2](https://www.cpc.ncep.noaa.gov/products/wesley/wgrib2/ens.html)
  tags such as `P-ENS=7`, rejecting unanchored substrings (`NONENS=+5`),
  trailing garbage (`ENS=+12junk`), and malformed signs (`ENS=+-0`, `ENS=-0`)
  while avoiding a per-line temporary string allocation.
- Enforced `CoalescedRange` validity and bounded range containment in
  `slice_entry()` even when callers pass a buffer larger than `range.length`.
- Clarified Ubuntu 24.04 CMake 3.31+ installation in `CONTRIBUTING.md` and
  corrected the installed `find_package(grib ...)` package name in
  `SECURITY.md` and `.github/workflows/release.yml`.

### Documentation

- Add separate build and test instructions for native Windows 11 x64 and
  Ubuntu 24.04 or 26.04 on WSL 2 in `CONTRIBUTING.md`.

## [0.3.0] - 2026-12-14

### Added

- Byte-range coalescing and slicing helpers (`CoalesceOptions`,
  `CoalescedRange`, `validate_byte_range`, `coalesce_ranges`, `slice_entry`)
  and `fetch_records` to retrieve multiple selected GRIB records in minimal
  HTTP 206 round trips while keeping all existing `get_range` and `extract_*`
  APIs unchanged.
- Opt-in Clang `libFuzzer` targets (`GRIB_BUILD_FUZZERS=ON`, LLVM Clang only)
  for GRIB2 decoding (`fuzz_grib_handle`) and sidecar parsing/coalescing
  (`fuzz_grib_sidecar`), backed by a compact seed/regression corpus
  (`tests/fuzz/corpus/`, `.gitattributes`) replayed deterministically in CTest
  and CI (Closes `#8`).
- Deterministic `SplitMix64` property-based tests (`tests/property_test.cpp`)
  covering NOMADS offset ordering, coalescing minimality and overflow bounds,
  exact slicing, and selector monotonicity/idempotence.
- Opt-in Google Benchmark suite (`GRIB_BUILD_BENCHMARKS=ON`, `v1.10.0`) with
  a dedicated allocation counter translation unit (`benchmarks/alloc_counter.cpp`)
  for NOMADS `.idx`, ECMWF `.index`, coalescing, and `sample_2t.grib2`
  decode/extract throughput.
- `GRIB_ENABLE_THREAD_SANITIZER`, `GRIB_WARNINGS_AS_ERRORS`, `.clang-tidy`,
  and expanded CI jobs (`build-linux-arm64`, `build-windows` in vcpkg manifest
  mode, `clang-tidy`, `sanitizers`, `thread-sanitizer`, Clang 19 `fuzz-replay`,
  and `benchmarks`).
- Doxygen configuration (`docs/Doxyfile`, `WARN_AS_ERROR=FAIL_ON_WARNINGS`),
  GitHub Pages workflow (`.github/workflows/docs.yml`), architecture SVG,
  Mermaid workflow diagram, and VHS terminal demo (`docs/assets/demo.gif`).
- Offline-staged packaging manifests: root `vcpkg.json`, overlay port
  `ports/grib-cpp/`, and Homebrew formula `Formula/grib-cpp.rb`.

### Changed

- Upgraded pinned dependencies to SHA-256-verified release archives:
  ECMWF ecCodes `2.47.0` -> `2.50.0` (with `ecbuild 3.16.0` staged offline),
  libaec `1.1.6` -> `1.1.8`, Glaze `v9.0.0` -> `v9.1.0`, and GoogleTest
  `v1.18.0`.
- Enabled ecCodes POSIX thread safety (`ENABLE_ECCODES_THREADS=ON`) on Unix
  builds and disabled C++ module scanning (`CMAKE_CXX_SCAN_FOR_MODULES=OFF`).
- Hardened `GRIB_ENABLE_SANITIZERS` with `-fno-sanitize-recover=all`.
- Normalized bitmap-masked grid cells in `GribHandle::values()` to quiet `NaN`
  and returned `ErrorCode::DecodeError` from `GribHandle::nearest()` when the
  nearest cell is masked or non-finite.

### Fixed

- Added GRIB2 Section 1–7 framing, grid dimension (`Ni`/`Nj`/`Ni*Nj`), and
  `bitsPerValue <= 64` safety validation before handing untrusted buffers to
  ecCodes, preventing corrupt section lengths, multi-gigabyte nearest-search
  allocations, and `bitsPerValue > 64` ecCodes assertions discovered during
  libFuzzer testing.
- Rejected duplicate `Content-Range` headers, bounded HTTP response header
  accumulation, and normalized negative ECMWF ensemble member fields to `-1`.
- Added portable Windows UTC time conversion (`gmtime_s`) in example binaries
  and MSVC static archive name mapping in `BuildEccodes.cmake` and
  `gribConfig.cmake.in`.

## [0.2.0] - 2026-10-25

### Fixed

- Bound GRIB header reads and distinguish truncated messages from EOF.
- Preserve full-width sidecar offsets and reject invalid numeric ranges.
- Validate HTTP ranges, Content-Range, body limits, and C callback failures.
- Guard moved-from handles, coordinates, retry delays, and token arithmetic.
- Install private decoder archives and licenses for relocated consumers.
- Correct ECMWF sidecar URLs, portable build defaults, hooks, and setup docs.

### Changed

- Require CMake 3.31 and thread-safe libcurl 7.85+; update Glaze to 9.0.0.
- Default tests, examples, and LTO to OFF for embedded builds.

## [0.1.1] - 2026-05-17

### Changed

- `GribIndexEntry` fields reordered largest-alignment-first and `record`
  narrowed to `uint32_t` — zero internal padding, `sizeof` 160 -> 144
  (~10% tighter `std::vector<GribIndexEntry>` over a multi-thousand-record
  sidecar, fewer cache lines per scan). Field-name API unchanged.

### CI

- Authenticated git rewrite for FetchContent on linux + macos. This SDK
  clones five github repos at build time (glaze, googletest, and via
  ExternalProject ecmwf/eccodes, MathisRosenhauer/libaec, ecbuild);
  anonymous clones were intermittently 403-rate-limited. Durable fix.

## [0.1.0] - 2026-05-17

### Added

- Initial public release. A C++23 SDK for fetching and decoding GRIB2
  weather-model output via HTTP byte-range reads — the cheap, low-latency
  way to pull one 2 m-temperature field (~1 MB) out of a multi-hundred-MB
  NOAA / ECMWF model file instead of downloading the whole thing.
- Layered static libraries: `grib_core` -> `grib_http` -> `grib_models`
  -> `grib_decode` -> `grib_api` -> `grib` (INTERFACE).
- `std::expected<T, Error>` for all returns; no exceptions.
- `HttpClient` (libcurl pimpl): GET and `get_range()` byte-range GET.
  Anonymous public S3 / NOMADS buckets need no SigV4, so there is **no
  aws-sdk-cpp dependency**.
- Byte-range sidecar parsers (`grib/sidecar.hpp`): `parse_nomads_idx`
  (plain-text `.idx`, length = next-offset minus offset) and
  `parse_ecmwf_index` (newline-delimited JSON `.index` with explicit
  `_offset`/`_length`, parsed with Glaze). The two formats are strictly
  separate — they share an entry shape but not their param vocabularies
  (NOMADS `TMP` vs ECMWF `2t`). `select()` filters by
  param/level/step/member.
- RAII ecCodes wrappers (`grib/handle.hpp`): `GribHandle`
  (`get_double/long/string`, `values()`, `nearest(lat,lon)`) and
  `GribFile` (iterates the messages in a multi-record blob).
- Station extraction (`grib/extract.hpp`): `extract_point`,
  `extract_points`, `extract_point_member`.
- Vendored, pinned, **static** ECMWF ecCodes 2.47.0 (Apache-2.0) built as
  an ExternalProject with `ENABLE_MEMFS=ON` (GRIB definitions embedded in
  the archive — no runtime filesystem dependency). libaec 1.1.6 is built
  from source as a pinned ExternalProject and fed to ecCodes (distro
  libaec is too old for ecCodes' `>= 1.1.4` config-mode check). JPEG2000
  (openjpeg) / PNG / CCSDS-AEC packings all enabled.
- House toolchain parity: `Makefile`
  (build/debug/test/lint/format/coverage/pre-commit/install-hooks),
  `tools/cpp_auto_audit.py` (bans bare local `auto`), `.clang-format`
  (LLVM, tabs, 100 col), GoogleTest via FetchContent, Glaze v7.6.0
  pinned to the estate-wide tag, CMake `install(EXPORT)` /
  `find_package(grib-cpp)`, auto-release-on-tag workflow.
- CI on `ubuntu-24.04` + `macos-latest` (build + test + lint) and
  markdown-lint. No Windows leg — ecCodes static + MEMFS is fragile
  under MSVC and the SDK is consumed only by Linux services.
- Public-domain NOAA GRIB2 2 m-temperature sample committed as a decode
  test fixture; deterministic offline sidecar tests.

[Unreleased]: https://github.com/Reddimus/grib-cpp/compare/v0.3.1...HEAD
[0.3.1]: https://github.com/Reddimus/grib-cpp/compare/v0.3.0...v0.3.1
[0.3.0]: https://github.com/Reddimus/grib-cpp/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/Reddimus/grib-cpp/compare/v0.1.2...v0.2.0
[0.1.1]: https://github.com/Reddimus/grib-cpp/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/Reddimus/grib-cpp/releases/tag/v0.1.0
