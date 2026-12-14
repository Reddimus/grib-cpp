// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "grib/extract.hpp"

#include "grib/handle.hpp"

#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace grib {

Result<double> extract_point(std::span<const std::byte> blob, double lat, double lon) {
	const Result<GribHandle> h = GribHandle::from_bytes(blob);
	if (!h) {
		return std::unexpected(h.error());
	}
	return h->nearest(lat, lon);
}

Result<std::vector<std::pair<std::string, double>>>
extract_points(std::span<const std::byte> blob, std::span<const Station> stations) {
	const Result<GribHandle> h = GribHandle::from_bytes(blob);
	if (!h) {
		return std::unexpected(h.error());
	}
	std::vector<std::pair<std::string, double>> out;
	out.reserve(stations.size());
	for (const Station& s : stations) {
		const Result<double> v = h->nearest(s.lat, s.lon);
		if (!v) {
			return std::unexpected(v.error());
		}
		out.emplace_back(s.id, *v);
	}
	return out;
}

Result<double> extract_point_member(std::span<const std::byte> blob, double lat, double lon,
									int member) {
	Result<GribFile> f = GribFile::open(blob);
	if (!f) {
		return std::unexpected(f.error());
	}
	while (true) {
		Result<std::optional<GribHandle>> msg = f->next();
		if (!msg) {
			return std::unexpected(msg.error());
		}
		if (!msg->has_value()) {
			break;
		}
		const GribHandle& h = **msg;
		long m = -1;
		const Result<long> pn = h.get_long("perturbationNumber");
		if (pn) {
			m = *pn;
		} else {
			const Result<long> num = h.get_long("number");
			if (num) {
				m = *num;
			}
		}
		if (m == member) {
			return h.nearest(lat, lon);
		}
	}
	return std::unexpected(Error::decode("no GRIB message with member " + std::to_string(member)));
}

Result<std::vector<FetchedRecord>> fetch_records(const HttpClient& client, std::string_view url,
												 std::span<const GribIndexEntry> entries,
												 CoalesceOptions options) {
	const Result<std::vector<CoalescedRange>> plan = coalesce_ranges(entries, options);
	if (!plan) {
		return std::unexpected(plan.error());
	}
	std::vector<FetchedRecord> out;
	out.reserve(entries.size());
	for (const CoalescedRange& range : *plan) {
		const Result<HttpResponse> response = client.get_range(url, range.offset, range.length);
		if (!response) {
			return std::unexpected(response.error());
		}
		if (response->status_code != 206) {
			return std::unexpected(Error::from_response(response->status_code, response->body));
		}
		const std::span<const std::byte> payload(
			reinterpret_cast<const std::byte*>(response->body.data()), response->body.size());
		for (const GribIndexEntry& entry : range.entries) {
			const Result<std::span<const std::byte>> sliced = slice_entry(range, entry, payload);
			if (!sliced) {
				return std::unexpected(sliced.error());
			}
			out.push_back(
				FetchedRecord{.entry = entry,
							  .bytes = std::string(reinterpret_cast<const char*>(sliced->data()),
												   sliced->size())});
		}
	}
	return out;
}

} // namespace grib
