// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "grib/extract.hpp"
#include "grib/handle.hpp"
#include "grib/sidecar.hpp"

#include <array>
#include <benchmark/benchmark.h>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "alloc_counter.hpp"

namespace {

std::string build_nomads_fixture(std::size_t records) {
	std::string out;
	out.reserve(records * 72U);
	std::uint64_t offset = 0;
	for (std::size_t i = 1; i <= records; ++i) {
		out += std::to_string(i);
		out += ':';
		out += std::to_string(offset);
		out += ":d=2026121400:";
		out += (i % 5U == 0U) ? "TMP:2 m above ground:6 hour fcst:ENS=+3:\n"
							  : "UGRD:10 m above ground:6 hour fcst:\n";
		offset += 131072ULL + static_cast<std::uint64_t>(i * 512U);
	}
	return out;
}

std::string build_ecmwf_fixture(std::size_t records) {
	std::string out;
	out.reserve(records * 128U);
	std::uint64_t offset = 0;
	for (std::size_t i = 0; i < records; ++i) {
		const std::uint64_t len = 98304ULL + static_cast<std::uint64_t>(i * 256U);
		out += R"({"type":"pf","stream":"enfo","step":"24","levtype":"sfc","param":")";
		out += (i % 4U == 0U) ? "2t" : "10u";
		out += R"(","number":")";
		out += std::to_string((i % 50U) + 1U);
		out += R"(","_offset":)";
		out += std::to_string(offset);
		out += R"(,"_length":)";
		out += std::to_string(len);
		out += "}\n";
		offset += len;
	}
	return out;
}

const std::string& sample_grib2_bytes() {
	static const std::string bytes = []() -> std::string {
		const std::string path = std::string(GRIB_FIXTURES_DIR) + "/sample_2t.grib2";
		std::ifstream file(path, std::ios::binary);
		if (!file) {
			return {};
		}
		return std::string((std::istreambuf_iterator<char>(file)),
						   std::istreambuf_iterator<char>());
	}();
	return bytes;
}

void BM_ParseNomadsIdx(benchmark::State& state) {
	const std::string payload = build_nomads_fixture(500U);
	std::uint64_t total_allocs = 0;
	std::uint64_t total_bytes = 0;
	for (auto _ : state) { // auto-ok
		grib::bench::reset_alloc_counters();
		grib::Result<std::vector<grib::GribIndexEntry>> parsed = grib::parse_nomads_idx(payload);
		benchmark::DoNotOptimize(parsed);
		const grib::bench::AllocSnapshot snap = grib::bench::snapshot_alloc_counters();
		total_allocs += snap.allocations;
		total_bytes += snap.bytes;
	}
	state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
							static_cast<std::int64_t>(payload.size()));
	state.counters["allocs/op"] =
		benchmark::Counter(static_cast<double>(total_allocs), benchmark::Counter::kAvgIterations);
	state.counters["bytes/op"] =
		benchmark::Counter(static_cast<double>(total_bytes), benchmark::Counter::kAvgIterations);
}

void BM_ParseEcmwfIndex(benchmark::State& state) {
	const std::string payload = build_ecmwf_fixture(500U);
	std::uint64_t total_allocs = 0;
	std::uint64_t total_bytes = 0;
	for (auto _ : state) { // auto-ok
		grib::bench::reset_alloc_counters();
		grib::Result<std::vector<grib::GribIndexEntry>> parsed = grib::parse_ecmwf_index(payload);
		benchmark::DoNotOptimize(parsed);
		const grib::bench::AllocSnapshot snap = grib::bench::snapshot_alloc_counters();
		total_allocs += snap.allocations;
		total_bytes += snap.bytes;
	}
	state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
							static_cast<std::int64_t>(payload.size()));
	state.counters["allocs/op"] =
		benchmark::Counter(static_cast<double>(total_allocs), benchmark::Counter::kAvgIterations);
	state.counters["bytes/op"] =
		benchmark::Counter(static_cast<double>(total_bytes), benchmark::Counter::kAvgIterations);
}

void BM_CoalesceRanges(benchmark::State& state) {
	std::vector<grib::GribIndexEntry> entries;
	entries.reserve(128U);
	std::uint64_t offset = 0;
	for (std::size_t i = 0; i < 128U; ++i) {
		grib::GribIndexEntry e;
		e.offset = offset;
		e.length = 65536ULL;
		e.record = static_cast<std::uint32_t>(i + 1U);
		entries.push_back(std::move(e));
		offset += (i % 4U == 3U) ? 262144ULL : 81920ULL;
	}
	const grib::CoalesceOptions opts{.max_gap_bytes = 65536ULL,
									 .max_range_bytes = 4ULL * 1024ULL * 1024ULL};
	for (auto _ : state) { // auto-ok
		grib::Result<std::vector<grib::CoalescedRange>> plan = grib::coalesce_ranges(entries, opts);
		benchmark::DoNotOptimize(plan);
	}
	state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations()) *
							static_cast<std::int64_t>(entries.size()));
}

void BM_DecodeGrib2Handle(benchmark::State& state) {
	const std::string& raw = sample_grib2_bytes();
	if (raw.empty()) {
		state.SkipWithError("sample_2t.grib2 fixture missing");
		return;
	}
	const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(raw.data()),
										   raw.size());
	for (auto _ : state) { // auto-ok
		const grib::Result<grib::GribHandle> handle = grib::GribHandle::from_bytes(bytes);
		if (handle) {
			grib::Result<long> edition = handle->get_long("editionNumber");
			benchmark::DoNotOptimize(edition);
		}
	}
	state.SetBytesProcessed(static_cast<std::int64_t>(state.iterations()) *
							static_cast<std::int64_t>(raw.size()));
}

void BM_ExtractPoint(benchmark::State& state) {
	const std::string& raw = sample_grib2_bytes();
	if (raw.empty()) {
		state.SkipWithError("sample_2t.grib2 fixture missing");
		return;
	}
	const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(raw.data()),
										   raw.size());
	for (auto _ : state) { // auto-ok
		grib::Result<double> temp = grib::extract_point(bytes, 40.7128, -74.0060);
		benchmark::DoNotOptimize(temp);
	}
}

void BM_ExtractPointsBatch(benchmark::State& state) {
	const std::string& raw = sample_grib2_bytes();
	if (raw.empty()) {
		state.SkipWithError("sample_2t.grib2 fixture missing");
		return;
	}
	const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(raw.data()),
										   raw.size());
	const std::array<grib::Station, 8> stations{{
		{"KJFK", 40.6413, -73.7781},
		{"KORD", 41.9742, -87.9073},
		{"KLAX", 33.9416, -118.4085},
		{"KDEN", 39.8561, -104.6737},
		{"KMIA", 25.7959, -80.2870},
		{"EGLL", 51.4700, -0.4543},
		{"LFPG", 49.0097, 2.5479},
		{"RJTT", 35.5494, 139.7798},
	}};
	for (auto _ : state) { // auto-ok
		grib::Result<std::vector<std::pair<std::string, double>>> vals =
			grib::extract_points(bytes, stations);
		benchmark::DoNotOptimize(vals);
	}
	state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations()) *
							static_cast<std::int64_t>(stations.size()));
}

BENCHMARK(BM_ParseNomadsIdx);
BENCHMARK(BM_ParseEcmwfIndex);
BENCHMARK(BM_CoalesceRanges);
BENCHMARK(BM_DecodeGrib2Handle);
BENCHMARK(BM_ExtractPoint);
BENCHMARK(BM_ExtractPointsBatch);

} // namespace
