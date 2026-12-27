# Releasing

Pushing a signed `vX.Y.Z` tag triggers `.github/workflows/release.yml`, which
verifies the tag matches `CMakeLists.txt` `PROJECT_VERSION`, extracts release
notes from the matching `## [X.Y.Z]` section of `CHANGELOG.md`, and publishes
the GitHub Release.

## Pre-release competitive quality bar

Right before cutting a new release, benchmark the release candidate against the
strongest real-world GRIB2/meteorological decoding and byte-range fetch C++
libraries. The release target is **top 2 in every applicable category**, backed
by reproducible evidence:

- **Features:** NOMADS and ECMWF sidecar index accuracy, bounded range
  arithmetic, truncation detection, private ecCodes/MEMFS/libaec packaging, and
  C-callback exception safety.
- **Testing:** deterministic offline fixture tests, relocated installed and
  `FetchContent` consumer tests, and live feed smoke verification without
  redundant bloat.
- **Documentation:** accurate, concise `README.md`, `CONTRIBUTING.md`,
  `CHANGELOG.md`, platform support boundaries (Linux/macOS/Windows), and
  examples.
- **Visual aids:** use images, videos, GIFs, SVGs, and Mermaid diagrams
  wherever they clarify architecture, sidecar/range fetch pipelines, or
  workflows as much as reasonably possible.
- **Time/space complexity and performance:** measured GRIB decoding throughput,
  partial-range bandwidth savings, memory footprint, and static archive size.
- **UI/UX, animations, and visual fidelity** *(where applicable to rendered
  docs or CLI/example output)*: clear hierarchy, scannable layout, and readable
  presentation.
- **User and contributor friendliness:** clear onboarding for both
  non-technical evaluators (supported platforms, install paths, upstream
  licenses) and developers/contributors (build/test/consumer commands and clear
  module boundaries).
- **System design and architecture:** private decoder headers, static/MEMFS
  packaging discipline, bounded JSON/range parsing, and clean error contracts.
- **Repository leanness and density:** high delivered value per line relative to
  total standing across the other categories—keep documentation, comments, and
  tests as short as reasonably possible without dropping real clarity or
  coverage.

Before every release, actively look for **new categories** relevant to
meteorological/binary-format C++ libraries and refresh the list of
**competitors and reference examples** so blind spots do not accumulate across
releases.

## Release checklist

1. Run offline fixture tests, lint, relocated installed/`FetchContent` consumer
   tests, and Markdown lint (`npx --yes markdownlint-cli2 "**/*.md"`).
2. Confirm installed packages include ecCodes, MEMFS, libaec archives, and
   upstream licenses.
3. Confirm version `X.Y.Z` matches across `CMakeLists.txt` (`PROJECT_VERSION`),
   `vcpkg.json`, `docs/Doxyfile`, `include/grib/http_client.hpp`,
   `tests/consumer/CMakeLists.txt`, and `CHANGELOG.md` (`## [X.Y.Z]`). Keep the
   README example, Homebrew formula, and vcpkg overlay on the published release.
4. Merge passing PRs to the default branch and confirm Linux, macOS, and
   Windows CI runs are green.
5. Push a signed `vX.Y.Z` tag and verify `.github/workflows/release.yml`
   publishes the GitHub Release cleanly.
6. After publishing `vX.Y.Z`, download the release tarball and open a follow-up
   PR updating the `GIT_TAG` in `README.md`, the URL and SHA-256 in
   `Formula/grib-cpp.rb`, the version in `ports/grib-cpp/vcpkg.json`, the SHA-512
   in `ports/grib-cpp/portfile.cmake`, and the matching `git-tree` in `versions/`
   (if present).
