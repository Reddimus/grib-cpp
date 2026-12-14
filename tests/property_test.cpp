// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
//
// Deterministic SplitMix64 property-based tests for sidecar offset ordering,
// byte-range coalescing/slicing arithmetic invariants, and selector matching.

#include "grib/sidecar.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <vector>

namespace {

class SplitMix64 {
public:
	explicit constexpr SplitMix64(std::uint64_t seed) noexcept : state_(seed) {}

	[[nodiscard]] constexpr std::uint64_t next() noexcept {
		std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
		z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31U);
	}

	[[nodiscard]] constexpr std::uint64_t range(std::uint64_t lo, std::uint64_t hi) noexcept {
		return lo + (next() % (hi - lo + 1ULL));
	}

private:
	std::uint64_t state_;
};

} // namespace

TEST(PropertySidecar, NomadsOffsetsRoundTripAndRejectNonIncreasing) {
	SplitMix64 rng(0x5a17c0de12345678ULL);
	for (int trial = 0; trial < 200; ++trial) {
		const std::size_t count = static_cast<std::size_t>(rng.range(1U, 24U));
		std::vector<std::uint64_t> offsets;
		offsets.reserve(count);
		std::uint64_t cursor = rng.range(0U, 500U);
		std::string idx;
		for (std::size_t i = 0; i < count; ++i) {
			offsets.push_back(cursor);
			idx += std::to_string(i + 1U) + ":" + std::to_string(cursor) +
				   ":d=2026121400:TMP:2 m above ground:6 hour fcst:\n";
			cursor += rng.range(1U, 100000U);
		}
		const grib::Result<std::vector<grib::GribIndexEntry>> parsed = grib::parse_nomads_idx(idx);
		ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
		ASSERT_EQ(parsed->size(), count);
		for (std::size_t i = 0; i + 1U < count; ++i) {
			EXPECT_EQ((*parsed)[i].offset, offsets[i]);
			EXPECT_EQ((*parsed)[i].length, offsets[i + 1U] - offsets[i]);
		}
		EXPECT_EQ(parsed->back().length, 0U);

		if (count >= 2U) {
			const std::string broken =
				"1:" + std::to_string(offsets[1]) + ":d=2026121400:TMP:2 m above ground:anl:\n" +
				"2:" + std::to_string(offsets[0]) + ":d=2026121400:UGRD:10 m above ground:anl:\n";
			EXPECT_FALSE(grib::parse_nomads_idx(broken).has_value());
		}
	}
}

TEST(PropertyCoalesce, PreservesContainmentMinimalityAndExactSlicing) {
	SplitMix64 rng(0xc0a1e5ce98765432ULL);
	constexpr std::size_t kFileSize = 65536U;
	std::vector<std::byte> synthetic_file(kFileSize);
	for (std::size_t i = 0; i < kFileSize; ++i) {
		synthetic_file[i] = static_cast<std::byte>((i * 37U + 11U) & 0xFFU);
	}

	for (int trial = 0; trial < 300; ++trial) {
		const std::size_t n = static_cast<std::size_t>(rng.range(0U, 20U));
		std::vector<grib::GribIndexEntry> entries;
		entries.reserve(n);
		for (std::size_t i = 0; i < n; ++i) {
			grib::GribIndexEntry e;
			const std::uint64_t off = rng.range(0U, kFileSize - 1U);
			const std::uint64_t max_len = kFileSize - off;
			const bool open_ended = (i + 1U == n) && ((rng.next() & 7U) == 0U);
			e.offset = off;
			e.length = open_ended ? 0U : rng.range(1U, std::min<std::uint64_t>(max_len, 2048U));
			e.record = static_cast<std::uint32_t>(i + 1U);
			entries.push_back(std::move(e));
		}

		const grib::CoalesceOptions opts{
			.max_gap_bytes = rng.range(0U, 4096U),
			.max_range_bytes = (rng.next() & 3U) == 0U ? 0U : rng.range(256U, 16384U),
		};
		const grib::Result<std::vector<grib::CoalescedRange>> result =
			grib::coalesce_ranges(entries, opts);
		ASSERT_TRUE(result.has_value()) << result.error().message;

		std::size_t total_covered = 0;
		for (std::size_t i = 0; i < result->size(); ++i) {
			const grib::CoalescedRange& r = (*result)[i];
			ASSERT_FALSE(r.entries.empty());
			total_covered += r.entries.size();
			EXPECT_TRUE(grib::validate_byte_range(r.offset, r.length));

			const std::size_t fetch_len = r.length == 0U
											  ? (kFileSize - static_cast<std::size_t>(r.offset))
											  : static_cast<std::size_t>(r.length);
			const std::span<const std::byte> fetched(synthetic_file.data() + r.offset, fetch_len);

			for (const grib::GribIndexEntry& e : r.entries) {
				EXPECT_GE(e.offset, r.offset);
				if (r.length > 0U) {
					ASSERT_GT(e.length, 0U);
					EXPECT_LE(e.offset + (e.length - 1U), r.offset + (r.length - 1U));
				}
				const grib::Result<std::span<const std::byte>> sliced =
					grib::slice_entry(r, e, fetched);
				ASSERT_TRUE(sliced.has_value()) << sliced.error().message;
				const std::size_t expected_len =
					e.length == 0U ? (kFileSize - static_cast<std::size_t>(e.offset))
								   : static_cast<std::size_t>(e.length);
				ASSERT_EQ(sliced->size(), expected_len);
				EXPECT_TRUE(
					std::equal(sliced->begin(), sliced->end(),
							   synthetic_file.begin() + static_cast<std::ptrdiff_t>(e.offset)));
			}

			if (i + 1U < result->size()) {
				const grib::CoalescedRange& next = (*result)[i + 1U];
				EXPECT_LE(r.offset, next.offset);
				if (r.length > 0U && next.length > 0U) {
					const std::uint64_t cur_last = r.offset + (r.length - 1U);
					const std::uint64_t next_last = next.offset + (next.length - 1U);
					const std::uint64_t gap =
						next.offset <= cur_last ? 0U : (next.offset - cur_last - 1U);
					const std::uint64_t merged_span = std::max(cur_last, next_last) - r.offset + 1U;
					const bool exceeds_gap = gap > opts.max_gap_bytes;
					const bool exceeds_cap =
						opts.max_range_bytes > 0U && merged_span > opts.max_range_bytes;
					EXPECT_TRUE(exceeds_gap || exceeds_cap);
				}
			}
		}
		EXPECT_EQ(total_covered, entries.size());
	}
}

TEST(PropertyCoalesce, RejectsOverflowNearUint64Max) {
	constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
	EXPECT_TRUE(grib::validate_byte_range(kMax, 0U));
	EXPECT_TRUE(grib::validate_byte_range(kMax, 1U));
	EXPECT_FALSE(grib::validate_byte_range(kMax, 2U));
	EXPECT_FALSE(grib::validate_byte_range(kMax - 5U, 7U));
	EXPECT_TRUE(grib::validate_byte_range(kMax - 5U, 6U));

	grib::GribIndexEntry bad;
	bad.offset = kMax - 10U;
	bad.length = 12U;
	const std::vector<grib::GribIndexEntry> bad_vec{bad};
	EXPECT_FALSE(grib::coalesce_ranges(bad_vec).has_value());

	// Adjacent valid 1-byte entries ending at UINT64_MAX must coalesce safely without wrap.
	grib::GribIndexEntry a;
	a.offset = kMax - 1U;
	a.length = 1U;
	grib::GribIndexEntry b;
	b.offset = kMax;
	b.length = 1U;
	const std::vector<grib::GribIndexEntry> edge_vec{b, a};
	const grib::Result<std::vector<grib::CoalescedRange>> coalesced =
		grib::coalesce_ranges(edge_vec, grib::CoalesceOptions{.max_gap_bytes = 0U});
	ASSERT_TRUE(coalesced.has_value());
	ASSERT_EQ(coalesced->size(), 1U);
	EXPECT_EQ((*coalesced)[0].offset, kMax - 1U);
	EXPECT_EQ((*coalesced)[0].length, 2U);
}

TEST(PropertySelector, MonotonicityAndIdempotence) {
	SplitMix64 rng(0x5e1ec70011223344ULL);
	const std::array<std::string, 4> params{"TMP", "UGRD", "VGRD", "PRMSL"};
	const std::array<std::string, 3> levels{"2 m above ground", "10 m above ground",
											"mean sea level"};
	const std::array<std::string, 3> steps{"anl", "6 hour fcst", "24 hour fcst"};

	for (int trial = 0; trial < 100; ++trial) {
		std::vector<grib::GribIndexEntry> entries;
		const std::size_t n = static_cast<std::size_t>(rng.range(1U, 30U));
		entries.reserve(n);
		for (std::size_t i = 0; i < n; ++i) {
			grib::GribIndexEntry e;
			e.param = params[static_cast<std::size_t>(rng.range(0U, params.size() - 1U))];
			e.level = levels[static_cast<std::size_t>(rng.range(0U, levels.size() - 1U))];
			e.step = steps[static_cast<std::size_t>(rng.range(0U, steps.size() - 1U))];
			e.member = static_cast<std::int32_t>(rng.range(0U, 4U)) - 1;
			e.offset = i * 100U;
			e.length = 100U;
			entries.push_back(std::move(e));
		}

		grib::GribSelector s1;
		s1.param = params[static_cast<std::size_t>(rng.range(0U, params.size() - 1U))];
		grib::GribSelector s2 = s1;
		s2.level = levels[static_cast<std::size_t>(rng.range(0U, levels.size() - 1U))];
		grib::GribSelector s3 = s2;
		s3.member = static_cast<int>(rng.range(0U, 3U));

		const std::vector<grib::GribIndexEntry> r1 = grib::select(entries, s1);
		const std::vector<grib::GribIndexEntry> r2 = grib::select(entries, s2);
		const std::vector<grib::GribIndexEntry> r3 = grib::select(entries, s3);

		EXPECT_LE(r1.size(), entries.size());
		EXPECT_LE(r2.size(), r1.size());
		EXPECT_LE(r3.size(), r2.size());

		// Idempotence: applying the same selector twice returns identical count.
		EXPECT_EQ(grib::select(r1, s1).size(), r1.size());
		EXPECT_EQ(grib::select(r2, s2).size(), r2.size());
		EXPECT_EQ(grib::select(r3, s3).size(), r3.size());
	}
}
