// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "fuzz_targets.hpp"

#include "grib/extract.hpp"
#include "grib/handle.hpp"
#include "grib/sidecar.hpp"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace grib::fuzz {

void fuzz_grib_handle_input(std::span<const std::byte> data) {
	const Result<GribHandle> handle = GribHandle::from_bytes(data);
	if (handle) {
		(void)handle->get_long("editionNumber");
		(void)handle->get_long("bitmapPresent");
		(void)handle->get_string("shortName");
		(void)handle->get_double("missingValue");

		const Result<long> points = handle->get_long("numberOfDataPoints");
		if (points && *points >= 0 && *points <= 1048576L) {
			(void)handle->values();
		}
		(void)handle->nearest(40.7128, -74.0060);
		(void)handle->nearest(-90.0, 180.0);
	}

	Result<GribFile> file = GribFile::open(data);
	if (file) {
		for (int msg_idx = 0; msg_idx < 8; ++msg_idx) {
			Result<std::optional<GribHandle>> next = file->next();
			if (!next || !next->has_value()) {
				break;
			}
			(void)(**next).get_long("editionNumber");
			(void)(**next).nearest(0.0, 0.0);
		}
	}

	(void)extract_point(data, 51.5074, -0.1278);
	(void)extract_point_member(data, 40.7128, -74.0060, 0);
}

namespace {

void exercise_entries(const std::vector<GribIndexEntry>& entries) {
	const GribSelector empty{};
	(void)select(entries, empty);

	if (!entries.empty()) {
		GribSelector sel;
		sel.param = entries.front().param;
		sel.member = entries.front().member;
		const std::vector<GribIndexEntry> subset = select(entries, sel);
		(void)coalesce_ranges(subset);
	}

	const Result<std::vector<CoalescedRange>> coalesced =
		coalesce_ranges(entries, CoalesceOptions{.max_gap_bytes = 64U, .max_range_bytes = 4096U});
	if (coalesced) {
		const std::vector<std::byte> small_buf(64U, std::byte{0});
		for (const CoalescedRange& range : *coalesced) {
			for (const GribIndexEntry& entry : range.entries) {
				(void)slice_entry(range, entry, small_buf);
			}
		}
	}
}

} // namespace

void fuzz_grib_sidecar_input(std::span<const std::byte> data) {
	const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());

	if (const Result<std::vector<GribIndexEntry>> nomads = parse_nomads_idx(text)) {
		exercise_entries(*nomads);
	}

	if (const Result<std::vector<GribIndexEntry>> ecmwf = parse_ecmwf_index(text)) {
		exercise_entries(*ecmwf);
	}

	if (data.size() >= 16U) {
		std::uint64_t off = 0;
		std::uint64_t len = 0;
		std::memcpy(&off, data.data(), sizeof(off));
		std::memcpy(&len, data.data() + sizeof(off), sizeof(len));
		(void)validate_byte_range(off, len);
	}
}

} // namespace grib::fuzz
