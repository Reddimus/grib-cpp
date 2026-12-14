// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file extract.hpp
/// @brief High-level station extraction and coalesced multi-record fetching.
///
/// Typical workflow: fetch a `.idx`/`.index` sidecar, filter records with
/// @ref grib::select, download bytes with @ref grib::HttpClient::get_range or
/// @ref grib::fetch_records, and extract station values via
/// @ref grib::extract_point, @ref grib::extract_points, or
/// @ref grib::extract_point_member.

#include "grib/error.hpp"
#include "grib/http_client.hpp"
#include "grib/sidecar.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace grib {

/// Named geographic station coordinates for batch extraction.
struct Station {
	std::string id;	 ///< Caller-defined station identifier (e.g. ICAO code)
	double lat{0.0}; ///< Latitude in degrees within `[-90, 90]`
	double lon{0.0}; ///< Longitude in degrees
};

/// A fetched GRIB record paired with the @ref GribIndexEntry that addressed it.
struct FetchedRecord {
	GribIndexEntry entry; ///< Source index metadata for the record
	std::string bytes;	  ///< Raw binary GRIB bytes sliced for @ref entry
};

/// Extract the nearest-grid-point value from the first GRIB message in @p blob.
/// @param blob Raw GRIB binary buffer.
/// @param lat Target latitude in degrees within `[-90, 90]`.
/// @param lon Target longitude in degrees.
/// @return Nearest finite grid value, or DecodeError.
[[nodiscard]] Result<double> extract_point(std::span<const std::byte> blob, double lat, double lon);

/// Extract the nearest-grid-point value for each station in @p stations from the
/// first GRIB message in @p blob, reusing one cached nearest-point search state.
/// @param blob Raw GRIB binary buffer.
/// @param stations List of target stations.
/// @return Pairs of `(station.id, value)` in input order, or DecodeError.
[[nodiscard]] Result<std::vector<std::pair<std::string, double>>>
extract_points(std::span<const std::byte> blob, std::span<const Station> stations);

/// Extract the nearest-grid-point value from the message in @p blob whose
/// ensemble member (`perturbationNumber`, fallback `number`) equals @p member.
/// @param blob Raw GRIB binary buffer containing one or more ensemble messages.
/// @param lat Target latitude in degrees within `[-90, 90]`.
/// @param lon Target longitude in degrees.
/// @param member Target ensemble member number (`0` for control).
/// @return Nearest finite grid value for @p member, or DecodeError.
[[nodiscard]] Result<double> extract_point_member(std::span<const std::byte> blob, double lat,
												  double lon, int member);

/// Fetch multiple selected GRIB records with minimal HTTP round trips.
///
/// Plans coalesced spans via @ref grib::coalesce_ranges, performs one validated
/// @ref grib::HttpClient::get_range call per span, and slices each requested
/// record in ascending offset order via @ref grib::slice_entry.
///
/// @param client Configured HttpClient used to execute range requests.
/// @param url Model GRIB2 object URL (or path relative to client base URL).
/// @param entries Selected index entries to fetch.
/// @param options Gap and maximum-span policy for coalescing.
/// @return Fetched records sorted by ascending byte offset, or Error.
[[nodiscard]] Result<std::vector<FetchedRecord>>
fetch_records(const HttpClient& client, std::string_view url,
			  std::span<const GribIndexEntry> entries, CoalesceOptions options = {});

} // namespace grib
