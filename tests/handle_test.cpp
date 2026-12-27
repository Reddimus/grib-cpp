// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
//
// Decodes the committed public-domain NOAA GRIB2 2 m-temperature sample
// (tests/fixtures/sample_2t.grib2) end-to-end through ecCodes.

#include "grib/extract.hpp"
#include "grib/handle.hpp"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <gtest/gtest.h>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string read_file(const std::string& path) {
	std::ifstream f(path, std::ios::binary);
	if (!f) {
		return {};
	}
	return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::string read_fixture() {
	return read_file(std::string(GRIB_FIXTURES_DIR) + "/sample_2t.grib2");
}

std::string read_corpus_seed(const std::string& name) {
	return read_file(std::string(GRIB_FUZZ_CORPUS_DIR) + "/grib_handle/" + name);
}

std::span<const std::byte> as_bytes(const std::string& s) {
	return std::span<const std::byte>(reinterpret_cast<const std::byte*>(s.data()), s.size());
}

} // namespace

TEST(GribFile, RejectsTruncatedHeadersInsteadOfReportingEof) {
	std::string bytes(40, 'x');
	bytes += std::string("GRIB\0\0\0\2", 8);
	grib::Result<grib::GribFile> file = grib::GribFile::open(as_bytes(bytes));
	ASSERT_TRUE(file);
	EXPECT_FALSE(file->next());
}

TEST(GribHandle, DecodesSample2t) {
	const std::string buf = read_fixture();
	ASSERT_FALSE(buf.empty()) << "Required sample_2t.grib2 fixture absent";
	grib::Result<grib::GribHandle> h = grib::GribHandle::from_bytes(as_bytes(buf));
	ASSERT_TRUE(h.has_value()) << h.error().message;

	grib::Result<long> edition = h->get_long("editionNumber");
	ASSERT_TRUE(edition.has_value()) << edition.error().message;
	EXPECT_EQ(*edition, 2);

	grib::Result<std::string> sn = h->get_string("shortName");
	ASSERT_TRUE(sn.has_value()) << sn.error().message;
	EXPECT_FALSE(sn->empty());

	grib::Result<std::vector<double>> vals = h->values();
	ASSERT_TRUE(vals.has_value()) << vals.error().message;
	EXPECT_GT(vals->size(), 0u);

	// NYC; 2 m air temperature in Kelvin must be physically sane.
	grib::Result<double> k = h->nearest(40.7128, -74.0060);
	ASSERT_TRUE(k.has_value()) << k.error().message;
	EXPECT_GT(*k, 180.0);
	EXPECT_LT(*k, 340.0);
}

TEST(GribFile, IteratesMessagesThenEnds) {
	const std::string buf = read_fixture();
	ASSERT_FALSE(buf.empty()) << "Required sample_2t.grib2 fixture absent";
	grib::Result<grib::GribFile> f = grib::GribFile::open(as_bytes(buf));
	ASSERT_TRUE(f.has_value());

	int count = 0;
	while (true) {
		grib::Result<std::optional<grib::GribHandle>> m = f->next();
		ASSERT_TRUE(m.has_value()) << m.error().message;
		if (!m->has_value()) {
			break;
		}
		++count;
	}
	EXPECT_GE(count, 1);
}

TEST(Extract, PointFromSample) {
	const std::string buf = read_fixture();
	ASSERT_FALSE(buf.empty()) << "Required sample_2t.grib2 fixture absent";
	grib::Result<double> v = grib::extract_point(as_bytes(buf), 40.7128, -74.0060);
	ASSERT_TRUE(v.has_value()) << v.error().message;
	EXPECT_GT(*v, 180.0);
	EXPECT_LT(*v, 340.0);
}

// ecCodes loads its MEMFS definition tree lazily on the first handle creation;
// that init is not thread-safe. Before the serialized-init guard in handle.cpp,
// many threads decoding concurrently on a cold process aborted with a flex
// scanner internal error. Hammer the path; every concurrent decode must succeed.
TEST(GribHandle, ConcurrentDecodeIsRaceFree) {
	const std::string buf = read_fixture();
	ASSERT_FALSE(buf.empty()) << "Required sample_2t.grib2 fixture absent";
	constexpr int kThreads = 16;
	std::atomic<int> ok{0};
	std::vector<std::thread> threads;
	threads.reserve(kThreads);
	for (int i = 0; i < kThreads; ++i) {
		threads.emplace_back([&] {
			const grib::Result<grib::GribHandle> h = grib::GribHandle::from_bytes(as_bytes(buf));
			if (h.has_value()) {
				ok.fetch_add(1, std::memory_order_relaxed);
			}
		});
	}
	for (std::thread& t : threads) {
		t.join();
	}
	EXPECT_EQ(ok.load(), kThreads);
}

TEST(GribHandle, RetainsDataAfterTheInputBufferIsDestroyed) {
	grib::Result<grib::GribHandle> handle = std::unexpected(grib::Error::decode("not loaded"));
	{
		const std::string data = read_fixture();
		handle = grib::GribHandle::from_bytes(as_bytes(data));
	}
	ASSERT_TRUE(handle);
	const grib::Result<long> edition = handle->get_long("editionNumber");
	ASSERT_TRUE(edition);
	EXPECT_EQ(*edition, 2);
}

TEST(GribHandle, CachedNearestSearchSurvivesMoves) {
	const std::string bytes = read_fixture();
	ASSERT_FALSE(bytes.empty());
	grib::Result<grib::GribHandle> first = grib::GribHandle::from_bytes(as_bytes(bytes));
	ASSERT_TRUE(first);
	const grib::Result<double> expected = first->nearest(40.7128, -74.0060);
	ASSERT_TRUE(expected);
	grib::GribHandle second = std::move(*first);
	EXPECT_FALSE(first->nearest(40.7128, -74.0060));
	EXPECT_DOUBLE_EQ(second.nearest(40.7128, -74.0060).value(), *expected);
	ASSERT_TRUE(second.nearest(51.5074, -0.1278));
	EXPECT_DOUBLE_EQ(second.nearest(40.7128, -74.0060).value(), *expected);
	grib::Result<grib::GribHandle> third = grib::GribHandle::from_bytes(as_bytes(bytes));
	ASSERT_TRUE(third);
	ASSERT_TRUE(third->nearest(0, 0));
	*third = std::move(second);
	EXPECT_DOUBLE_EQ(third->nearest(40.7128, -74.0060).value(), *expected);
}

TEST(GribHandle, RejectsMalformedSectionFramingAndBadCoords) {
	for (const char* seed :
		 {"03_empty.bin", "04_truncated_header.bin", "05_truncated_sec0.bin", "06_missing_7777.bin",
		  "07_overflow_total_len.bin", "08_zero_section_len.bin", "09_overflow_section_len.bin",
		  "10_bogus_section_num.bin", "11_grib1_truncated.bin"}) {
		SCOPED_TRACE(seed);
		const std::string raw = read_corpus_seed(seed);
		EXPECT_FALSE(grib::GribHandle::from_bytes(as_bytes(raw)).has_value());
	}

	const std::string buf = read_fixture();
	ASSERT_FALSE(buf.empty());
	const grib::Result<grib::GribHandle> h = grib::GribHandle::from_bytes(as_bytes(buf));
	ASSERT_TRUE(h);
	EXPECT_FALSE(h->nearest(std::numeric_limits<double>::quiet_NaN(), 0.0));
	EXPECT_FALSE(h->nearest(91.0, 0.0));
	EXPECT_FALSE(h->nearest(0.0, std::numeric_limits<double>::infinity()));
	EXPECT_FALSE(h->get_string(std::string("short\0Name", 10)));

	// Regressions: huge Ni (1.07e9), bitsPerValue > 64, and unknown-template leaks must fail
	// safely.
	for (const char* reg : {"13_oom_huge_ni_regression.grib2", "14_bpv_over_64_regression.grib2"}) {
		SCOPED_TRACE(reg);
		const std::string seed = read_corpus_seed(reg);
		ASSERT_FALSE(seed.empty());
		const grib::Result<grib::GribHandle> reg_h = grib::GribHandle::from_bytes(as_bytes(seed));
		if (reg_h) {
			EXPECT_FALSE(reg_h->nearest(40.7128, -74.0060).has_value());
			EXPECT_FALSE(reg_h->values().has_value());
		}
	}
	{
		const std::string seed = read_corpus_seed("15_unknown_template_leak_regression.grib2");
		ASSERT_FALSE(seed.empty());
		EXPECT_FALSE(grib::GribHandle::from_bytes(as_bytes(seed)).has_value());
	}
}

TEST(GribHandle, NormalizesBitmapMissingValuesToNaNAndRejectsMaskedNearest) {
	const std::string masked = read_corpus_seed("02_minimal_bitmap_2x2.grib2");
	ASSERT_FALSE(masked.empty());
	const grib::Result<grib::GribHandle> h = grib::GribHandle::from_bytes(as_bytes(masked));
	ASSERT_TRUE(h.has_value()) << h.error().message;

	const grib::Result<std::vector<double>> vals = h->values();
	ASSERT_TRUE(vals.has_value()) << vals.error().message;
	ASSERT_EQ(vals->size(), 4U);
	EXPECT_DOUBLE_EQ((*vals)[0], 285.0);
	EXPECT_TRUE(std::isnan((*vals)[1]));
	EXPECT_DOUBLE_EQ((*vals)[2], 290.0);
	EXPECT_TRUE(std::isnan((*vals)[3]));

	// Unmasked grid point (40.0 N, 285.0 E == -75.0 W) decodes cleanly.
	const grib::Result<double> ok_pt = h->nearest(40.0, -75.0);
	ASSERT_TRUE(ok_pt.has_value()) << ok_pt.error().message;
	EXPECT_DOUBLE_EQ(*ok_pt, 285.0);

	// Masked grid point (40.0 N, 286.0 E == -74.0 W) fails with DecodeError instead of 9999.
	const grib::Result<double> masked_pt = h->nearest(40.0, -74.0);
	ASSERT_FALSE(masked_pt.has_value());
	EXPECT_EQ(masked_pt.error().code, grib::ErrorCode::DecodeError);
}

TEST(GribHandle, NormalizesComplexPackingEmbeddedMissingValuesWithoutBitmap) {
	const std::string complex_missing = read_corpus_seed("16_complex_missing_2x2.grib2");
	ASSERT_FALSE(complex_missing.empty());
	const grib::Result<grib::GribHandle> h =
		grib::GribHandle::from_bytes(as_bytes(complex_missing));
	ASSERT_TRUE(h.has_value()) << h.error().message;

	const grib::Result<long> bitmap_present = h->get_long("bitmapPresent");
	ASSERT_TRUE(bitmap_present.has_value());
	EXPECT_EQ(*bitmap_present, 0);

	const grib::Result<long> mvmu = h->get_long("missingValueManagementUsed");
	ASSERT_TRUE(mvmu.has_value());
	EXPECT_EQ(*mvmu, 1);

	const grib::Result<std::vector<double>> vals = h->values();
	ASSERT_TRUE(vals.has_value()) << vals.error().message;
	ASSERT_EQ(vals->size(), 4U);
	EXPECT_DOUBLE_EQ((*vals)[0], 285.0);
	EXPECT_TRUE(std::isnan((*vals)[1]));
	EXPECT_DOUBLE_EQ((*vals)[2], 290.0);
	EXPECT_TRUE(std::isnan((*vals)[3]));

	const grib::Result<double> ok_pt = h->nearest(40.0, -75.0);
	ASSERT_TRUE(ok_pt.has_value()) << ok_pt.error().message;
	EXPECT_DOUBLE_EQ(*ok_pt, 285.0);

	const grib::Result<double> missing_pt = h->nearest(40.0, -74.0);
	ASSERT_FALSE(missing_pt.has_value());
	EXPECT_EQ(missing_pt.error().code, grib::ErrorCode::DecodeError);

	// Collision safety: patch Section 5 referenceValue (bytes 154..157) from 280.0 to 9994.0 so
	// physical cells decode to [9999.0, missing, 10004.0, missing]. Valid 9999.0 must NOT be
	// mistaken for ecCodes' default 9999.0 missingValue sentinel.
	std::string colliding = complex_missing;
	ASSERT_GE(colliding.size(), 158U);
	// IEEE-754 big-endian float32(9994.0f) == 0x461c2800
	colliding[154] = static_cast<char>(0x46);
	colliding[155] = static_cast<char>(0x1c);
	colliding[156] = static_cast<char>(0x28);
	colliding[157] = static_cast<char>(0x00);

	const grib::Result<grib::GribHandle> ch = grib::GribHandle::from_bytes(as_bytes(colliding));
	ASSERT_TRUE(ch.has_value()) << ch.error().message;

	const grib::Result<std::vector<double>> cvals = ch->values();
	ASSERT_TRUE(cvals.has_value()) << cvals.error().message;
	ASSERT_EQ(cvals->size(), 4U);
	EXPECT_DOUBLE_EQ((*cvals)[0], 9999.0);
	EXPECT_TRUE(std::isnan((*cvals)[1]));
	EXPECT_DOUBLE_EQ((*cvals)[2], 10004.0);
	EXPECT_TRUE(std::isnan((*cvals)[3]));

	const grib::Result<double> valid_9999 = ch->nearest(40.0, -75.0);
	ASSERT_TRUE(valid_9999.has_value()) << valid_9999.error().message;
	EXPECT_DOUBLE_EQ(*valid_9999, 9999.0);

	const grib::Result<double> true_missing = ch->nearest(40.0, -74.0);
	ASSERT_FALSE(true_missing.has_value());
	EXPECT_EQ(true_missing.error().code, grib::ErrorCode::DecodeError);
}

TEST(GribFile, IteratesMultiMessageBufferAndDetectsTrailingTruncation) {
	const std::string single = read_corpus_seed("01_minimal_2x2.grib2");
	ASSERT_FALSE(single.empty());
	const std::string doubled = single + single;
	grib::Result<grib::GribFile> file = grib::GribFile::open(as_bytes(doubled));
	ASSERT_TRUE(file);

	int count = 0;
	while (true) {
		grib::Result<std::optional<grib::GribHandle>> next = file->next();
		ASSERT_TRUE(next.has_value()) << next.error().message;
		if (!next->has_value()) {
			break;
		}
		++count;
	}
	EXPECT_EQ(count, 2);

	const std::string truncated_tail = single + single.substr(0, 24);
	grib::Result<grib::GribFile> bad_file = grib::GribFile::open(as_bytes(truncated_tail));
	ASSERT_TRUE(bad_file);
	const grib::Result<std::optional<grib::GribHandle>> first = bad_file->next();
	ASSERT_TRUE(first && first->has_value());
	const grib::Result<std::optional<grib::GribHandle>> second = bad_file->next();
	EXPECT_FALSE(second.has_value());
}
