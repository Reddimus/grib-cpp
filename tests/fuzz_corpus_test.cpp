// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
//
// Deterministic CTest replay of the libFuzzer seed/regression corpus across
// exact-sized heap buffers so ASan/UBSan catch any out-of-bounds reads.

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <string>
#include <vector>

#include "fuzz/fuzz_targets.hpp"

namespace {

std::vector<std::byte> read_exact_bytes(const std::filesystem::path& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		ADD_FAILURE() << "Failed to open " << path;
		return {};
	}
	const std::string raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	std::vector<std::byte> exact(raw.size());
	for (std::size_t i = 0; i < raw.size(); ++i) {
		exact[i] = static_cast<std::byte>(static_cast<unsigned char>(raw[i]));
	}
	return exact;
}

std::vector<std::filesystem::path> list_sorted_files(const std::filesystem::path& dir) {
	std::vector<std::filesystem::path> files;
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir)) {
		if (entry.is_regular_file()) {
			files.push_back(entry.path());
		}
	}
	std::sort(files.begin(), files.end());
	return files;
}

} // namespace

TEST(FuzzCorpusReplay, ReplaysGribHandleSeedsAndFixture) {
	const std::filesystem::path corpus_dir =
		std::filesystem::path(GRIB_FUZZ_CORPUS_DIR) / "grib_handle";
	const std::vector<std::filesystem::path> files = list_sorted_files(corpus_dir);
	ASSERT_FALSE(files.empty());

	for (const std::filesystem::path& path : files) {
		SCOPED_TRACE(path.filename().string());
		const std::vector<std::byte> exact = read_exact_bytes(path);
		grib::fuzz::fuzz_grib_handle_input(exact);
	}

	const std::filesystem::path fixture =
		std::filesystem::path(GRIB_FIXTURES_DIR) / "sample_2t.grib2";
	ASSERT_TRUE(std::filesystem::exists(fixture));
	const std::vector<std::byte> fixture_bytes = read_exact_bytes(fixture);
	ASSERT_FALSE(fixture_bytes.empty());
	grib::fuzz::fuzz_grib_handle_input(fixture_bytes);
}

TEST(FuzzCorpusReplay, ReplaysSidecarSeeds) {
	const std::filesystem::path corpus_dir =
		std::filesystem::path(GRIB_FUZZ_CORPUS_DIR) / "grib_sidecar";
	const std::vector<std::filesystem::path> files = list_sorted_files(corpus_dir);
	ASSERT_FALSE(files.empty());

	for (const std::filesystem::path& path : files) {
		SCOPED_TRACE(path.filename().string());
		const std::vector<std::byte> exact = read_exact_bytes(path);
		grib::fuzz::fuzz_grib_sidecar_input(exact);
	}
}
