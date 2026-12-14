// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file sidecar.hpp
/// @brief GRIB2 byte-range sidecar parsers, record selection, and range coalescing.
///
/// Two strictly-separate inventory formats share an entry shape but keep their
/// parameter vocabularies separate (NOMADS uses `TMP`, ECMWF uses `2t`):
///
///  - NOMADS `.idx`: plain text, one record per line:
///    `record:byteoffset:d=YYYYMMDDHH:VAR:LEVEL:FCST:[ENS=..]`
///    Record length is derived as `next.offset - this.offset` (final record = 0).
///  - ECMWF `.index`: newline-delimited JSON objects with explicit `_offset`
///    and `_length` fields.

#include "grib/error.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// @namespace grib
/// @brief Public API namespace for grib-cpp.
namespace grib {

/// One addressable GRIB record within a model file.
///
/// Fields are ordered largest-alignment-first so the struct has zero internal
/// padding (`sizeof == 144`), packing multi-thousand-record inventories tightly.
struct GribIndexEntry {
	std::string param;		 ///< Parameter name (NOMADS: "TMP"; ECMWF: "2t")
	std::string level;		 ///< Level string (NOMADS: "2 m above ground"; ECMWF: "sfc")
	std::string step;		 ///< Forecast step / lead-time token
	std::string raw;		 ///< Original unparsed inventory line
	std::uint64_t offset{0}; ///< First byte of the GRIB record (inclusive)
	std::uint64_t length{0}; ///< Record byte length; 0 means open-ended (to EOF)
	std::uint32_t record{0}; ///< 1-based record number (NOMADS `.idx`; 0 for ECMWF)
	std::int32_t member{-1}; ///< Ensemble member (0 == control, -1 == deterministic / n/a)
};

/// Filter criteria for @ref select.
///
/// Each set string field performs a substring match against the corresponding
/// @ref GribIndexEntry field; @ref member performs an exact match.
struct GribSelector {
	std::optional<std::string> param; ///< Substring match on GribIndexEntry::param
	std::optional<std::string> level; ///< Substring match on GribIndexEntry::level
	std::optional<std::string> step;  ///< Substring match on GribIndexEntry::step
	std::optional<int> member;		  ///< Exact match on GribIndexEntry::member
};

/// Policy controlling how @ref coalesce_ranges merges adjacent or nearby records.
struct CoalesceOptions {
	/// Maximum unused byte gap allowed between two records merged into one HTTP range.
	std::uint64_t max_gap_bytes{64 * 1024};
	/// Maximum total byte span of a single merged HTTP range (0 disables the cap).
	std::uint64_t max_range_bytes{16 * 1024 * 1024};
};

/// One coalesced HTTP byte range covering one or more selected @ref GribIndexEntry records.
struct CoalescedRange {
	std::uint64_t offset{0};			 ///< Start byte of the coalesced range (inclusive)
	std::uint64_t length{0};			 ///< Total byte span; 0 means open-ended to EOF
	std::vector<GribIndexEntry> entries; ///< Selected entries covered by this range, offset-sorted
};

/// Validate that (`offset`, `length`) does not overflow 64-bit inclusive byte arithmetic.
/// @param offset Starting byte offset (inclusive).
/// @param length Byte count; 0 denotes an open-ended range to EOF.
/// @return True when the range is representable without uint64 overflow.
[[nodiscard]] constexpr bool validate_byte_range(std::uint64_t offset,
												 std::uint64_t length) noexcept {
	return length == 0 || length - 1 <= std::numeric_limits<std::uint64_t>::max() - offset;
}

/// Parse a NOMADS-style plain-text `.idx` inventory.
/// @param text Full `.idx` text payload.
/// @return Parsed records with derived byte lengths, or ParseError.
[[nodiscard]] Result<std::vector<GribIndexEntry>> parse_nomads_idx(std::string_view text);

/// Parse an ECMWF newline-delimited JSON `.index` inventory.
/// @param text Full `.index` NDJSON payload.
/// @return Parsed records with validated 64-bit offsets and lengths, or ParseError.
[[nodiscard]] Result<std::vector<GribIndexEntry>> parse_ecmwf_index(std::string_view text);

/// Return entries matching @p sel (substring on param/level/step, exact on member).
/// @param entries Candidate index entries.
/// @param sel Filter selector (empty selector returns all entries).
/// @return Matching entries in their original order.
[[nodiscard]] std::vector<GribIndexEntry> select(const std::vector<GribIndexEntry>& entries,
												 const GribSelector& sel);

/// Coalesce selected index entries into minimal ranges (non-overlapping for
/// non-overlapping fixed-length entries).
///
/// Sorts a copy of @p entries by ascending offset, rejects overflowing byte
/// ranges, and merges adjacent or nearby fixed-length entries whenever the gap
/// between them is at most @ref grib::CoalesceOptions::max_gap_bytes and either
/// @p next is contained in the current range or the merged span fits within
/// @ref grib::CoalesceOptions::max_range_bytes (when non-zero). Open-ended
/// entries (`length == 0`) are kept as separate ranges so every merged range
/// has a bounded size.
///
/// @param entries Selected index entries to coalesce.
/// @param options Gap and maximum-span thresholds.
/// @return Sorted coalesced ranges, or InvalidRequest on overflow.
[[nodiscard]] Result<std::vector<CoalescedRange>>
coalesce_ranges(std::span<const GribIndexEntry> entries, CoalesceOptions options = {});

/// Slice a single @p entry's raw bytes from a buffer fetched for @p range.
///
/// Validates offset containment and length bounds without integer overflow.
///
/// @param range The coalesced range that produced @p buffer.
/// @param entry One entry belonging to @p range.
/// @param buffer Raw response payload returned for @p range.
/// @return Subspan covering exactly @p entry, or InvalidRequest if out of bounds.
[[nodiscard]] Result<std::span<const std::byte>> slice_entry(const CoalescedRange& range,
															 const GribIndexEntry& entry,
															 std::span<const std::byte> buffer);

} // namespace grib
