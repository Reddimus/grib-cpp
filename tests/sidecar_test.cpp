// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "grib/rate_limit.hpp"
#include "grib/retry.hpp"
#include "grib/sidecar.hpp"

#include <atomic>
#include <gtest/gtest.h>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using grib::GribIndexEntry;
using grib::GribSelector;

TEST(NomadsIdx, ParsesOffsetsLengthsAndFields) {
	const std::string idx = "1:0:d=2026051700:PRMSL:mean sea level:anl:\n"
							"2:1048576:d=2026051700:TMP:2 m above ground:anl:\n"
							"3:2097152:d=2026051700:UGRD:10 m above ground:anl:\n";

	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_nomads_idx(idx);
	ASSERT_TRUE(r.has_value()) << r.error().message;
	const std::vector<GribIndexEntry>& e = *r;
	ASSERT_EQ(e.size(), 3u);

	EXPECT_EQ(e[0].record, 1u);
	EXPECT_EQ(e[0].offset, 0u);
	EXPECT_EQ(e[0].length, 1048576u); // next.offset - this.offset
	EXPECT_EQ(e[0].param, "PRMSL");

	EXPECT_EQ(e[1].param, "TMP");
	EXPECT_EQ(e[1].level, "2 m above ground");
	EXPECT_EQ(e[1].offset, 1048576u);
	EXPECT_EQ(e[1].length, 1048576u);

	EXPECT_EQ(e[2].length, 0u); // final record is open-ended
	EXPECT_EQ(e[2].member, -1);
}

TEST(NomadsIdx, ParsesEnsembleMember) {
	const std::string idx = "1:0:d=2026051700:TMP:2 m above ground:6 hour fcst:ENS=low-res ctl:\n"
							"2:500:d=2026051700:TMP:2 m above ground:6 hour fcst:ENS=+5:\n"
							"3:900:d=2026051700:TMP:2 m above ground:6 hour fcst:NONENS=+5:\n"
							"4:1200:d=2026051700:TMP:2 m above ground:6 hour fcst:ENS=+12junk:\n"
							"5:1500:d=2026051700:TMP:2 m above ground:6 hour fcst:ENS=+-0:\n"
							"6:1800:d=2026051700:TMP:2 m above ground:6 hour fcst:ENS=-0:\n";
	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_nomads_idx(idx);
	ASSERT_TRUE(r.has_value()) << r.error().message;
	ASSERT_EQ(r->size(), 6U);
	EXPECT_EQ((*r)[0].member, 0);  // control
	EXPECT_EQ((*r)[1].member, 5);  // perturbed +5
	EXPECT_EQ((*r)[2].member, -1); // unanchored substring must not match
	EXPECT_EQ((*r)[3].member, -1); // trailing garbage must not match
	EXPECT_EQ((*r)[4].member, -1); // double sign (+-0) must not alias control 0
	EXPECT_EQ((*r)[5].member, -1); // negative zero (-0) must not alias control 0
}

TEST(NomadsIdx, RecognizesOnlyCompleteWgrib2MemberFields) {
	const std::vector<std::pair<std::string, int>> cases{
		{"P-ENS=7", 7},	  {"MM-ENS=7", 7},	 {"NP-ENS=7", 7},  {"IC-ENS=7", 7},
		{"MP-ENS=7", 7},  {"ICMP-ENS=7", 7}, {"XP-ENS=7", -1}, {"P-ENS=7junk", -1},
		{"P-ENS=+7", -1}, {"P-ENS=ctl", -1}};
	for (const auto& [tag, expected] : cases) {
		SCOPED_TRACE(tag);
		const grib::Result<std::vector<GribIndexEntry>> parsed =
			grib::parse_nomads_idx("1:0:d=2026051700:TMP:surface:anl:extra:" + tag + ":");
		ASSERT_TRUE(parsed);
		ASSERT_EQ(parsed->size(), 1U);
		EXPECT_EQ(parsed->front().member, expected);
	}
}

TEST(NomadsIdx, RejectsBadOffset) {
	const std::string idx = "1:NOTANUMBER:d=2026:TMP:2 m above ground:anl:\n";
	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_nomads_idx(idx);
	EXPECT_FALSE(r.has_value());
}

TEST(EcmwfIndex, ParsesJsonLines) {
	const std::string index =
		R"({"type":"fc","stream":"oper","step":"0","levtype":"sfc","param":"2t","_offset":1234,"_length":5678})"
		"\n"
		R"({"type":"cf","number":"0","levtype":"sfc","param":"2t","step":"24","_offset":9000,"_length":1000})"
		"\n"
		R"({"type":"pf","number":"12","levtype":"sfc","param":"2t","step":"24","_offset":10000,"_length":1000})"
		"\n";

	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_ecmwf_index(index);
	ASSERT_TRUE(r.has_value()) << r.error().message;
	const std::vector<GribIndexEntry>& e = *r;
	ASSERT_EQ(e.size(), 3u);

	EXPECT_EQ(e[0].offset, 1234u);
	EXPECT_EQ(e[0].length, 5678u);
	EXPECT_EQ(e[0].param, "2t");
	EXPECT_EQ(e[0].level, "sfc");
	EXPECT_EQ(e[0].step, "0");
	EXPECT_EQ(e[0].member, -1); // deterministic fc

	EXPECT_EQ(e[1].member, 0);	// cf == control
	EXPECT_EQ(e[2].member, 12); // pf number 12

	const grib::Result<std::vector<GribIndexEntry>> neg_zero =
		grib::parse_ecmwf_index(R"({"type":"pf","number":"-0","_offset":100,"_length":50})"
								"\n");
	ASSERT_TRUE(neg_zero.has_value()) << neg_zero.error().message;
	ASSERT_EQ(neg_zero->size(), 1U);
	EXPECT_EQ((*neg_zero)[0].member, -1);
}

TEST(EcmwfIndex, RejectsBadJson) {
	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_ecmwf_index("{not json}\n");
	EXPECT_FALSE(r.has_value());
}

TEST(EcmwfIndex, RejectsOutOfRangeOffset) {
	// Regression: _offset/_length were cast double->uint64 with no validation;
	// a negative or absurdly large value is UB to cast and would drive a garbage
	// HTTP Range. Such lines must error, not silently parse.
	grib::Result<std::vector<GribIndexEntry>> neg =
		grib::parse_ecmwf_index(R"({"param":"2t","_offset":-5,"_length":1000})"
								"\n");
	EXPECT_FALSE(neg.has_value());
	grib::Result<std::vector<GribIndexEntry>> huge =
		grib::parse_ecmwf_index(R"({"param":"2t","_offset":1e30,"_length":1000})"
								"\n");
	EXPECT_FALSE(huge.has_value());
}

TEST(Select, FiltersByParamLevelMember) {
	const std::string idx = "1:0:d=2026051700:PRMSL:mean sea level:anl:\n"
							"2:100:d=2026051700:TMP:2 m above ground:anl:ENS=low-res ctl:\n"
							"3:200:d=2026051700:TMP:2 m above ground:anl:ENS=+3:\n";
	grib::Result<std::vector<GribIndexEntry>> r = grib::parse_nomads_idx(idx);
	ASSERT_TRUE(r.has_value());

	GribSelector by_param;
	by_param.param = "TMP";
	EXPECT_EQ(grib::select(*r, by_param).size(), 2u);

	GribSelector by_member;
	by_member.member = 3;
	std::vector<GribIndexEntry> m = grib::select(*r, by_member);
	ASSERT_EQ(m.size(), 1u);
	EXPECT_EQ(m[0].offset, 200u);

	GribSelector empty;
	EXPECT_EQ(grib::select(*r, empty).size(), 3u);
}

TEST(SidecarRegression, RejectsPartialNumbersAndTrailingJson) {
	EXPECT_FALSE(grib::parse_nomads_idx("1:12junk:d=20261025:TMP:2 m above ground:anl:"));
	EXPECT_FALSE(grib::parse_ecmwf_index(R"({"_offset":0,"_length":1} garbage)"));
	EXPECT_FALSE(grib::parse_ecmwf_index(R"({"_offset":0.5,"_length":1})"));
	EXPECT_FALSE(grib::parse_ecmwf_index(R"({"_offset":100,"_length":0})"));
	EXPECT_FALSE(grib::parse_ecmwf_index(R"({"_offset":-0.0,"_length":10})"));
}

TEST(SidecarRegression, PreservesFullWidthOffsetsAndRejectsAmbiguousFloats) {
	const grib::Result<std::vector<grib::GribIndexEntry>> parsed =
		grib::parse_ecmwf_index(R"({"_offset":9007199254740993,"_length":1})");
	ASSERT_TRUE(parsed);
	EXPECT_EQ(parsed->front().offset, 9007199254740993ULL);
	EXPECT_FALSE(grib::parse_ecmwf_index(R"({"_offset":9.007199254740993e15,"_length":1})"));
}

TEST(Retry, TypedErrorsHonorPolicyFlags) {
	grib::RetryPolicy policy;
	policy.initial_delay = std::chrono::milliseconds{0};
	EXPECT_TRUE(grib::should_retry(grib::Error::rate_limited("busy"), policy));
	EXPECT_TRUE(grib::should_retry(grib::Error::server("busy"), policy));
	int calls = 0;
	const grib::Result<grib::HttpResponse> result = grib::with_retry(
		[&]() -> grib::Result<grib::HttpResponse> {
			if (++calls < 3) {
				return std::unexpected(grib::Error::rate_limited("busy"));
			}
			return grib::HttpResponse{.status_code = 200};
		},
		policy);
	EXPECT_TRUE(result);
	EXPECT_EQ(calls, 3);
	policy.retry_on_rate_limit = false;
	policy.retry_on_server_error = false;
	EXPECT_FALSE(grib::should_retry(grib::Error::rate_limited("busy"), policy));
	EXPECT_FALSE(grib::should_retry(grib::Error::server("busy"), policy));
}

TEST(RateLimiter, BurstAndResetWithZeroWait) {
	grib::RateLimiter limiter(
		{.max_tokens = 2, .refill_interval = std::chrono::hours{1}, .initial_tokens = 2});
	EXPECT_TRUE(limiter.acquire_for(std::chrono::milliseconds{0}));
	EXPECT_TRUE(limiter.try_acquire());
	EXPECT_FALSE(limiter.try_acquire());
	limiter.reset();
	EXPECT_EQ(limiter.available_tokens(), 2);
}
TEST(RateLimiter, RefillPermitsAcquisitionFromEmptyBucket) {
	grib::RateLimiter limiter(
		{.max_tokens = 1, .refill_interval = std::chrono::milliseconds{5}, .initial_tokens = 0});
	EXPECT_TRUE(limiter.acquire_for(std::chrono::seconds{1}));
}
TEST(RateLimiter, InvalidConfigurationAndLongDeadlineAreBounded) {
	grib::RateLimiter invalid(
		{.max_tokens = 0, .refill_interval = std::chrono::milliseconds{-1}, .initial_tokens = 100});
	EXPECT_EQ(invalid.config().max_tokens, 1);
	EXPECT_EQ(invalid.config().initial_tokens, 1);
	EXPECT_EQ(invalid.config().refill_interval.count(), 100);
	grib::RateLimiter empty({.max_tokens = 1,
							 .refill_interval = std::chrono::milliseconds::max(),
							 .initial_tokens = 0});
	EXPECT_FALSE(empty.acquire_for(std::chrono::milliseconds{1}));
}
TEST(RateLimiter, ConcurrentAcquisitionCannotSpendTheSameTokenTwice) {
	grib::RateLimiter limiter(
		{.max_tokens = 16, .refill_interval = std::chrono::hours{1}, .initial_tokens = 16});
	std::atomic<int> acquired = 0;
	std::vector<std::thread> threads;
	for (int i = 0; i < 8; ++i) {
		threads.emplace_back([&]() {
			for (int n = 0; n < 100; ++n)
				if (limiter.try_acquire())
					++acquired;
		});
	}
	for (std::thread& thread : threads)
		thread.join();
	EXPECT_EQ(acquired, 16);
	EXPECT_EQ(limiter.available_tokens(), 0);
}

TEST(Coalesce, MergesAdjacentAndNearbyRecordsAndSlicesCleanly) {
	std::vector<GribIndexEntry> entries(3);
	entries[0].offset = 100;
	entries[0].length = 50;
	entries[0].param = "TMP";
	entries[1].offset = 170; // 20-byte gap <= 64
	entries[1].length = 30;
	entries[1].param = "DPT";
	entries[2].offset = 1000; // 800-byte gap > 64
	entries[2].length = 40;
	entries[2].param = "UGRD";

	const grib::Result<std::vector<grib::CoalescedRange>> plan = grib::coalesce_ranges(
		entries, grib::CoalesceOptions{.max_gap_bytes = 64, .max_range_bytes = 1024});
	ASSERT_TRUE(plan.has_value()) << plan.error().message;
	ASSERT_EQ(plan->size(), 2U);

	EXPECT_EQ((*plan)[0].offset, 100U);
	EXPECT_EQ((*plan)[0].length, 100U);
	ASSERT_EQ((*plan)[0].entries.size(), 2U);

	EXPECT_EQ((*plan)[1].offset, 1000U);
	EXPECT_EQ((*plan)[1].length, 40U);
	ASSERT_EQ((*plan)[1].entries.size(), 1U);

	std::string raw(100, 'X');
	raw.replace(0, 50, 50, 'A');
	raw.replace(70, 30, 30, 'B');
	const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(raw.data()),
										   raw.size());
	const grib::Result<std::span<const std::byte>> first =
		grib::slice_entry((*plan)[0], (*plan)[0].entries[0], bytes);
	const grib::Result<std::span<const std::byte>> second =
		grib::slice_entry((*plan)[0], (*plan)[0].entries[1], bytes);
	ASSERT_TRUE(first && second);
	EXPECT_EQ(first->size(), 50U);
	EXPECT_EQ(second->size(), 30U);
	EXPECT_EQ(static_cast<char>((*first)[0]), 'A');
	EXPECT_EQ(static_cast<char>((*second)[0]), 'B');

	// Bounded range containment must hold even when the caller passes a larger buffer.
	GribIndexEntry outside;
	outside.offset = 180;
	outside.length = 30; // extends to byte 209, past range [100, 199]
	const std::string oversized(200, 'Z');
	const std::span<const std::byte> big_buf(reinterpret_cast<const std::byte*>(oversized.data()),
											 oversized.size());
	const grib::Result<std::span<const std::byte>> rejected =
		grib::slice_entry((*plan)[0], outside, big_buf);
	ASSERT_FALSE(rejected.has_value());
	EXPECT_EQ(rejected.error().code, grib::ErrorCode::InvalidRequest);
}
