# grib-cpp

[![Sponsor](https://img.shields.io/badge/Sponsor-GitHub%20Sponsors-ea4aaa?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/Reddimus)

C++23 library for reading NOAA and ECMWF GRIB2 weather-model forecasts via
sidecar indexes, coalesced HTTP byte-range fetches, and a private static
ecCodes decoder with embedded MEMFS tables.

## Why byte-range GRIB2 reads matter

A single global NOAA GFS or ECMWF IFS forecast file is typically **300–500 MB**
and bundles hundreds of atmospheric variables across dozens of pressure levels.
If an application only needs 2 m air temperature (`TMP` / `2t`) at a handful of
cities or weather stations, downloading the entire forecast file wastes over
**99.5%** of the transfer bandwidth, adds seconds of network latency per cycle,
and inflates cloud egress and memory costs.

NOAA and ECMWF publish tiny companion **sidecar index files** (~30–80 KB)
alongside every GRIB2 object listing the exact byte offset and length of each
record. `grib-cpp` parses the sidecar, filters to the exact fields you want,
optionally coalesces nearby records into minimal validated HTTP `206 Partial
Content` requests (~100 KB–1 MB), and decodes the grid directly in memory with
zero external runtime data files.

## Visual tour

![grib-cpp byte-range and static MEMFS architecture](docs/assets/architecture.svg)

### End-to-end byte-range workflow

```mermaid
flowchart LR
    A["1. GET Sidecar<br/>(.idx or .index, ~50 KB)"] --> B["2. Parse &amp; Select<br/>parse_nomads_idx / parse_ecmwf_index"]
    B --> C["3. Coalesce Ranges<br/>coalesce_ranges()"]
    C --> D["4. HTTP 206 Range GET<br/>Validated Content-Range (~100 KB–1 MB)"]
    D --> E["5. Static MEMFS Decode<br/>GribHandle / GribFile (ecCodes 2.50.0)"]
    E --> F["6. Station Extraction<br/>extract_point / extract_points -> K"]
```

### Partial GRIB2 byte-range extraction demo

![grib-cpp partial GRIB2 byte-range demo](docs/assets/demo.gif)

```text
$ ./build/examples/example_nomads_idx
record 580 offset=403173326 length=879880
NYC 2 m temp: 280.72 K (45.6254 F)

$ ./build/examples/example_ecmwf_index
offset=5756856 length=317058
London 2 m temp: 283.657 K
```

Note: exact byte offsets and temperatures vary with the latest forecast cycle.

## NOMADS `.idx` vs ECMWF `.index`

Keep NOAA/NOMADS and ECMWF conventions separate — `grib-cpp` shares the
`GribIndexEntry` record shape across both parsers while never mixing their
parameter vocabularies:

| Aspect | NOAA / NOMADS (`.idx`) | ECMWF Open Data (`.index`) |
| :--- | :--- | :--- |
| Sidecar URL rule | Append `.idx` to `.grib2` / model URL | Replace `.grib2` suffix with `.index` |
| Wire format | Colon-delimited plain text | Newline-delimited JSON (parsed via Glaze `generic_u64`) |
| Record length | Implicit (`next.offset - offset`; last record `0`) | Explicit `_offset` and `_length` integers |
| 2 m temperature param | `TMP` | `2t` |
| Surface / 2 m level | `2 m above ground` | `sfc` (`levtype`) |
| Pressure level | `500 mb` | `500` (`levelist`) |
| Control ensemble member | `ENS=low-res ctl` / `ENS=hi-res ctl` (`member == 0`) | `"type":"cf"` (`member == 0`) |
| Perturbed member `N` | `ENS=+N` or `P-ENS=N` (`member == N`) | `"type":"pf","number":"N"` (`member == N`) |
| Parser entrypoint | `grib::parse_nomads_idx()` | `grib::parse_ecmwf_index()` |

## Platform support matrix

| Platform | Toolchain | Status | Notes |
| :--- | :--- | :--- | :--- |
| Linux `x86_64` | GCC 13+ / Clang 18+ | Primary (CI verified) | Full tests, consumers, ASan/UBSan, TSan, `clang-tidy`, Clang 19 libFuzzer replay, benchmarks |
| Linux `arm64` | GCC 13+ / Clang 18+ | Primary (CI verified) | Native `ubuntu-24.04-arm` build and test suite |
| macOS `arm64` / `x86_64` | AppleClang / Homebrew LLVM | Primary (CI verified) | Full tests, relocated consumers, Homebrew formula (`Formula/grib-cpp.rb`) |
| Windows 11+ `x64` | MSVC 19.44+ with vcpkg | CI verified | Build with Ninja and the root `vcpkg.json` manifest |
| Ubuntu on WSL 2 `x86_64` | GCC + Ninja | Tested on Ubuntu 26.04 | Build in the Linux filesystem with the Ubuntu dependencies below |

## Build and test

[Build and test from source on Windows 11 or Ubuntu under WSL 2](CONTRIBUTING.md#windows-11-and-ubuntu-on-wsl).

Install CMake 3.31+, a C++23 compiler, Python 3 (build-only for ecCodes MEMFS
embedding), libcurl 7.85+ (with thread-safe `curl_global_init`), OpenJPEG,
libpng, and zlib development packages. CMake builds **ecCodes 2.50.0**,
**libaec 1.1.8**, and **Glaze v9.1.0** from SHA-256-verified source archives.

```sh
make build       # Release build (builds static ecCodes + libaec + SDK)
make test        # Run unit, SplitMix64 property, and fuzz-corpus tests
make lint        # Check clang-format and explicit-type policy
make tidy        # Run clang-tidy across src/ and examples/
make docs        # Build Doxygen HTML reference (zero warnings)
make bench       # Build and dry-run Google Benchmark suite
make consumers   # Verify relocated find_package + FetchContent consumers
```

Enable strict sanitizers with `-DGRIB_ENABLE_SANITIZERS=ON` (ASan + UBSan with
`-fno-sanitize-recover=all`), `-DGRIB_ENABLE_THREAD_SANITIZER=ON` (TSan), or
LLVM Clang libFuzzer targets with `-DGRIB_BUILD_FUZZERS=ON`. See
[CONTRIBUTING.md](CONTRIBUTING.md) for full recipes.

## Integration and installation

### CMake `FetchContent`

```cmake
include(FetchContent)
FetchContent_Declare(grib_cpp
    GIT_REPOSITORY https://github.com/Reddimus/grib-cpp.git
    GIT_TAG v0.3.1)
FetchContent_MakeAvailable(grib_cpp)
target_link_libraries(your_target PRIVATE grib::grib)
```

Tests, examples, benchmarks, fuzzers, and LTO default to `OFF` in embedded
builds, and parent compiler flags are preserved.

### Installed CMake package, Homebrew, and vcpkg

Installed consumers use `find_package(grib CONFIG REQUIRED)` and link
`grib::grib`. The install tree bundles the private static decoder archives
(`libeccodes.a`, `libeccodes_memfs.a`, `libaec.a`, `libsz.a`) and upstream
licenses so downstream builds need no ecCodes headers or original build tree.

- **Homebrew (Linux/macOS):** offline-staged formula in
  [Formula/grib-cpp.rb](Formula/grib-cpp.rb) with pinned SHA-256 `resource`
  blocks for Glaze, ecCodes, libaec, and ecbuild.
- **vcpkg:** manifest in [vcpkg.json](vcpkg.json) and offline-staged overlay
  port in [ports/grib-cpp/](ports/grib-cpp/portfile.cmake).

## Usage: coalesced multi-record fetch & extraction

```cpp
#include <grib/grib.hpp>

grib::HttpClient client(grib::HttpClientConfig{});
const grib::Result<grib::HttpResponse> idx = client.get(grib_url + ".idx");
const grib::Result<std::vector<grib::GribIndexEntry>> all = grib::parse_nomads_idx(idx->body);

grib::GribSelector sel;
sel.level = "2 m above ground";
const std::vector<grib::GribIndexEntry> wanted = grib::select(*all, sel);

// Merge nearby records (<= 64 KiB gap, <= 16 MiB span) into minimal HTTP 206 requests.
const grib::Result<std::vector<grib::FetchedRecord>> records =
    grib::fetch_records(client, grib_url, wanted);
if (records && !records->empty()) {
    const std::string& raw = records->front().bytes;
    const std::span<const std::byte> bytes(
        reinterpret_cast<const std::byte*>(raw.data()), raw.size());
    const grib::Result<double> nyc_kelvin = grib::extract_point(bytes, 40.7128, -74.0060);
}
```

Run `make run-nomads-idx` or `make run-ecmwf-index` for live end-to-end
examples against yesterday's 00z cycle.

## API guarantees

- **Exact 64-bit offsets:** sidecar parsers preserve full `uint64_t` offsets
  and reject invalid numbers, fractional offsets, unordered NOMADS offsets,
  and unsupported NOMADS submessage IDs.
- **Validated HTTP 206:** `get_range` checks range overflow, HTTP 206 status
  (failing if a server ignores `Range`), a single matching `Content-Range`
  header, exact body length, and bounded header/body limits (64 MiB default;
  set `max_response_bytes = 0` for larger full-file downloads).
- **Hardened GRIB2 framing & missing values:** GRIB2 Section 1–7 framing and
  grid size bounds are validated before decoding. Truncated messages return
  `ErrorCode::DecodeError` rather than clean EOF. Bitmap-masked cells and
  complex-packing embedded missing values (`missingValueManagementUsed != 0`)
  become quiet `NaN` in `GribHandle::values()`, and `GribHandle::nearest()`
  returns `ErrorCode::DecodeError` when the nearest cell is masked, missing,
  or non-finite.
- **Thread safety:** `GribHandle` construction serializes first-time ecCodes
  initialization and enables ecCodes POSIX locks on Unix; independent handles
  decode concurrently across threads. `HttpClient` requires external
  synchronization (use one instance per thread).
- **Error contract:** expected request, parse, and decode failures return
  `grib::Result<T>` (`std::expected<T, Error>`); C callbacks never unwind
  exceptions.

## Static MEMFS and upstream licenses

`grib-cpp` itself is licensed under the **MIT License**. Rather than shipping
an external `/usr/share/eccodes/definitions` directory that breaks in minimal
containers or relocated binaries, `cmake/BuildEccodes.cmake` compiles **ECMWF
ecCodes 2.50.0** (Apache-2.0) statically with `ENABLE_MEMFS=ON`, baking the
GRIB definition tables directly into `libeccodes_memfs.a` (Python 3 is used
only during compilation). **libaec 1.1.8** (BSD-2-Clause) is also statically
built, while OpenJPEG (BSD-2-Clause), libpng, zlib, and libcurl remain system
dependencies. **Glaze v9.1.0** (MIT) parses ECMWF `.index` files privately.

This project deliberately does **not** use NCEPLIBS-g2c (LGPL-3.0) or wgrib2.
See [NOTICE](NOTICE), [CONTRIBUTING.md](CONTRIBUTING.md), and
[SECURITY.md](SECURITY.md) for full details.
