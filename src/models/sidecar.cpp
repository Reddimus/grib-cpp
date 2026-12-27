// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "grib/sidecar.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <glaze/glaze.hpp>
#include <glaze/json/generic.hpp>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace grib {

namespace {

template <typename Parser>
Result<std::vector<GribIndexEntry>> parse_lines(std::string_view text, Parser&& parse_line) {
	std::vector<GribIndexEntry> entries;
	std::size_t start = 0;
	while (start <= text.size()) {
		const std::size_t pos = text.find('\n', start);
		std::string_view line =
			pos == std::string_view::npos ? text.substr(start) : text.substr(start, pos - start);
		if (!line.empty() && line.back() == '\r') {
			line.remove_suffix(1);
		}
		if (!line.empty()) {
			Result<std::optional<GribIndexEntry>> parsed = parse_line(line);
			if (!parsed) {
				return std::unexpected(parsed.error());
			}
			if (parsed->has_value()) {
				entries.push_back(std::move(**parsed));
			}
		}
		if (pos == std::string_view::npos) {
			break;
		}
		start = pos + 1;
	}
	return entries;
}

std::vector<std::string_view> split(std::string_view s, char delim) {
	std::vector<std::string_view> out;
	std::size_t start = 0;
	while (start <= s.size()) {
		const std::size_t pos = s.find(delim, start);
		if (pos == std::string_view::npos) {
			out.push_back(s.substr(start));
			break;
		}
		out.push_back(s.substr(start, pos - start));
		start = pos + 1;
	}
	return out;
}

bool to_u64(std::string_view s, std::uint64_t& out) {
	const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), out);
	return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

int parse_non_negative_member(std::string_view digits) noexcept {
	if (digits.empty() || digits.front() < '0' || digits.front() > '9') {
		return -1;
	}
	std::uint32_t n = 0;
	const std::from_chars_result result =
		std::from_chars(digits.data(), digits.data() + digits.size(), n);
	return (result.ec == std::errc{} && result.ptr == digits.data() + digits.size() &&
			n <= static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
			   ? static_cast<int>(n)
			   : -1;
}

// wgrib2 -ens (Code Table 4.6). Only plain ENS permits control names or a plus sign.
int parse_nomads_member(std::span<const std::string_view> trailing_fields) {
	for (const std::string_view field : trailing_fields) {
		const std::size_t sep = field.find('=');
		if (sep == std::string_view::npos) {
			continue;
		}
		const std::string_view tag = field.substr(0, sep);
		const std::string_view tok = field.substr(sep + 1);
		if (tag == "MM-ENS" || tag == "NP-ENS" || tag == "P-ENS" || tag == "IC-ENS" ||
			tag == "MP-ENS" || tag == "ICMP-ENS") {
			return parse_non_negative_member(tok);
		}
		if (tag != "ENS") {
			continue;
		}
		if (tok == "low-res ctl" || tok == "hi-res ctl" || tok == "ctl") {
			return 0;
		}
		const std::string_view digits = (!tok.empty() && tok.front() == '+') ? tok.substr(1) : tok;
		return parse_non_negative_member(digits);
	}
	return -1;
}

std::string generic_to_string(const glz::generic_u64& value) {
	if (value.is_string()) {
		return value.get<std::string>();
	}
	if (const std::uint64_t* number = value.get_if<std::uint64_t>()) {
		return std::to_string(*number);
	}
	if (const std::int64_t* number = value.get_if<std::int64_t>()) {
		return std::to_string(*number);
	}
	if (const double* number = value.get_if<double>(); number && std::isfinite(*number)) {
		char buffer[64];
		const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), *number);
		if (result.ec == std::errc{}) {
			return {buffer, result.ptr};
		}
	}
	return {};
}

bool exact_u64(const glz::generic_u64& value, std::uint64_t& out) {
	if (const std::uint64_t* number = value.get_if<std::uint64_t>()) {
		out = *number;
		return true;
	}
	if (const std::int64_t* number = value.get_if<std::int64_t>(); number && *number >= 0) {
		out = static_cast<std::uint64_t>(*number);
		return true;
	}
	if (const double* number = value.get_if<double>();
		number && std::isfinite(*number) && !std::signbit(*number) && *number >= 0 &&
		*number < 9007199254740992.0 && std::trunc(*number) == *number) {
		out = static_cast<std::uint64_t>(*number);
		return true;
	}
	return false;
}

struct ReadOptions : glz::opts {
	bool validate_trailing_whitespace = true;
};

inline constexpr ReadOptions kReadOptions{{.null_terminated = false}};

} // namespace

Result<std::vector<GribIndexEntry>> parse_nomads_idx(std::string_view text) {
	Result<std::vector<GribIndexEntry>> parsed =
		parse_lines(text, [](std::string_view line) -> Result<std::optional<GribIndexEntry>> {
			// record:offset:d=DATE:VAR:LEVEL:FCST:[trailing...]
			const std::vector<std::string_view> f = split(line, ':');
			if (f.size() < 6) {
				return std::nullopt; // not an inventory line
			}
			GribIndexEntry e;
			e.raw = std::string(line);
			std::uint64_t rec = 0;
			if (!to_u64(f[0], rec) || rec == 0 || rec > std::numeric_limits<std::uint32_t>::max()) {
				return std::unexpected(
					Error::parse("nomads .idx: invalid or unsupported submessage record"));
			}
			e.record = static_cast<std::uint32_t>(rec);
			if (!to_u64(f[1], e.offset)) {
				return std::unexpected(
					Error::parse("nomads .idx: bad byte offset in: " + std::string(line)));
			}
			e.param = std::string(f[3]);
			e.level = std::string(f[4]);
			e.step = std::string(f[5]);
			e.member = parse_nomads_member(std::span<const std::string_view>(f).subspan(6));
			return e;
		});
	if (!parsed) {
		return std::unexpected(parsed.error());
	}

	// Length = next record's offset - this offset (final = open-ended 0).
	std::vector<GribIndexEntry>& entries = *parsed;
	for (std::size_t i = 0; i + 1 < entries.size(); ++i) {
		if (entries[i + 1].offset <= entries[i].offset) {
			return std::unexpected(Error::parse("nomads .idx: offsets must increase"));
		}
		entries[i].length = entries[i + 1].offset - entries[i].offset;
	}
	return parsed;
}

Result<std::vector<GribIndexEntry>> parse_ecmwf_index(std::string_view text) {
	return parse_lines(text, [](std::string_view line) -> Result<std::optional<GribIndexEntry>> {
		glz::generic_u64 root{};
		const glz::error_ctx ec = glz::read<kReadOptions>(root, line);
		if (ec || !root.is_object()) {
			return std::unexpected(
				Error::parse("ecmwf .index: invalid JSON line: " + std::string(line)));
		}
		const glz::generic_u64::object_t& obj = root.get_object();

		GribIndexEntry e;
		e.raw = std::string(line);

		const glz::generic_u64::object_t::const_iterator it_off = obj.find("_offset");
		const glz::generic_u64::object_t::const_iterator it_len = obj.find("_length");
		if (it_off == obj.end() || it_len == obj.end() || !it_off->second.is_number() ||
			!it_len->second.is_number()) {
			return std::unexpected(
				Error::parse("ecmwf .index: missing _offset/_length in: " + std::string(line)));
		}
		if (!exact_u64(it_off->second, e.offset) || !exact_u64(it_len->second, e.length) ||
			e.length == 0 || !validate_byte_range(e.offset, e.length)) {
			return std::unexpected(Error::parse("ecmwf .index: invalid byte range"));
		}

		const glz::generic_u64::object_t::const_iterator it_param = obj.find("param");
		if (it_param != obj.end()) {
			e.param = generic_to_string(it_param->second);
		}
		const glz::generic_u64::object_t::const_iterator it_lt = obj.find("levtype");
		const glz::generic_u64::object_t::const_iterator it_ll = obj.find("levelist");
		if (it_ll != obj.end()) {
			e.level = generic_to_string(it_ll->second);
		} else if (it_lt != obj.end()) {
			e.level = generic_to_string(it_lt->second);
		}
		const glz::generic_u64::object_t::const_iterator it_step = obj.find("step");
		if (it_step != obj.end()) {
			e.step = generic_to_string(it_step->second);
		}
		// type: "cf" (control) -> member 0; "pf" + number -> member N.
		const glz::generic_u64::object_t::const_iterator it_type = obj.find("type");
		const glz::generic_u64::object_t::const_iterator it_num = obj.find("number");
		if (it_type != obj.end() && it_type->second.is_string() &&
			it_type->second.get<std::string>() == "cf") {
			e.member = 0;
		} else if (it_num != obj.end()) {
			const std::string n = generic_to_string(it_num->second);
			e.member = parse_non_negative_member(n);
		}
		return e;
	});
}

std::vector<GribIndexEntry> select(const std::vector<GribIndexEntry>& entries,
								   const GribSelector& sel) {
	std::vector<GribIndexEntry> out;
	for (const GribIndexEntry& e : entries) {
		if (sel.param && e.param.find(*sel.param) == std::string::npos) {
			continue;
		}
		if (sel.level && e.level.find(*sel.level) == std::string::npos) {
			continue;
		}
		if (sel.step && e.step.find(*sel.step) == std::string::npos) {
			continue;
		}
		if (sel.member && e.member != *sel.member) {
			continue;
		}
		out.push_back(e);
	}
	return out;
}

Result<std::vector<CoalescedRange>> coalesce_ranges(std::span<const GribIndexEntry> entries,
													CoalesceOptions options) {
	if (entries.empty()) {
		return std::vector<CoalescedRange>{};
	}
	std::vector<GribIndexEntry> sorted(entries.begin(), entries.end());
	for (const GribIndexEntry& entry : sorted) {
		if (!validate_byte_range(entry.offset, entry.length)) {
			return std::unexpected(Error::invalid_request("Byte range overflow in index entry"));
		}
	}
	std::ranges::stable_sort(sorted, [](const GribIndexEntry& a, const GribIndexEntry& b) {
		if (a.offset != b.offset) {
			return a.offset < b.offset;
		}
		const bool a_open = (a.length == 0);
		const bool b_open = (b.length == 0);
		if (a_open != b_open) {
			return !a_open;
		}
		return a.length < b.length;
	});

	constexpr std::uint64_t kMaxU64 = std::numeric_limits<std::uint64_t>::max();
	std::vector<CoalescedRange> ranges;
	ranges.reserve(sorted.size());

	for (const GribIndexEntry& next : sorted) {
		if (ranges.empty()) {
			ranges.push_back(
				CoalescedRange{.offset = next.offset, .length = next.length, .entries = {next}});
			continue;
		}
		CoalescedRange& cur = ranges.back();
		if (cur.length == 0 || next.length == 0) {
			ranges.push_back(
				CoalescedRange{.offset = next.offset, .length = next.length, .entries = {next}});
			continue;
		}

		const std::uint64_t cur_last = cur.offset + (cur.length - 1);
		const std::uint64_t next_last = next.offset + (next.length - 1);
		const std::uint64_t gap = next.offset <= cur_last ? 0 : (next.offset - cur_last - 1);
		const std::uint64_t merged_last = std::max(cur_last, next_last);
		const std::uint64_t span_minus_1 = merged_last - cur.offset;

		const bool fits_u64 = (span_minus_1 < kMaxU64);
		const std::uint64_t merged_length = fits_u64 ? (span_minus_1 + 1) : 0;
		const bool contained = merged_last <= cur_last;
		const bool within_cap = contained || options.max_range_bytes == 0 ||
								(fits_u64 && merged_length <= options.max_range_bytes);

		if (fits_u64 && gap <= options.max_gap_bytes && within_cap) {
			cur.length = merged_length;
			cur.entries.push_back(next);
		} else {
			ranges.push_back(
				CoalescedRange{.offset = next.offset, .length = next.length, .entries = {next}});
		}
	}
	return ranges;
}

Result<std::span<const std::byte>> slice_entry(const CoalescedRange& range,
											   const GribIndexEntry& entry,
											   std::span<const std::byte> buffer) {
	if (!validate_byte_range(range.offset, range.length) ||
		!validate_byte_range(entry.offset, entry.length) || entry.offset < range.offset) {
		return std::unexpected(Error::invalid_request("Index entry precedes coalesced range"));
	}
	const std::uint64_t rel = entry.offset - range.offset;
	const std::uint64_t buf_size = static_cast<std::uint64_t>(buffer.size());
	if (rel > buf_size) {
		return std::unexpected(Error::invalid_request("Index entry offset exceeds fetched buffer"));
	}
	if (entry.length == 0) {
		if (range.length != 0) {
			return std::unexpected(
				Error::invalid_request("Open-ended entry cannot be sliced from a bounded range"));
		}
		return buffer.subspan(static_cast<std::size_t>(rel));
	}
	if (range.length != 0 && (rel > range.length || entry.length > range.length - rel)) {
		return std::unexpected(Error::invalid_request("Index entry exceeds coalesced range"));
	}
	if (entry.length > buf_size - rel) {
		return std::unexpected(Error::invalid_request("Index entry length exceeds fetched buffer"));
	}
	return buffer.subspan(static_cast<std::size_t>(rel), static_cast<std::size_t>(entry.length));
}

} // namespace grib
