// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include "grib/handle.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <eccodes.h>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace grib {

namespace {

constexpr std::size_t kMaxStringLength = 16ULL * 1024ULL * 1024ULL;
constexpr std::size_t kMaxGridPoints = 32ULL * 1024ULL * 1024ULL;

codes_handle* as_handle(void* p) noexcept {
	return static_cast<codes_handle*>(p);
}

// ecCodes loads its MEMFS-embedded definition tree lazily on the first handle
// creation; that init mutates global parser state, so serialize the FIRST handle
// creation process-wide via double-checked locking.
std::mutex g_eccodes_init_mtx;
std::atomic<bool> g_eccodes_ready{false};

codes_handle* make_handle_serialized(const void* msg, std::size_t len) {
	if (!g_eccodes_ready.load(std::memory_order_acquire)) {
		const std::scoped_lock<std::mutex> lock(g_eccodes_init_mtx);
		if (!g_eccodes_ready.load(std::memory_order_relaxed)) {
			codes_handle* const h = codes_handle_new_from_message_copy(nullptr, msg, len);
			if (h != nullptr && codes_is_defined(h, "7777") != 0) {
				g_eccodes_ready.store(true, std::memory_order_release);
			}
			return h;
		}
	}
	return codes_handle_new_from_message_copy(nullptr, msg, len);
}

codes_handle* make_validated_handle(const void* msg, std::size_t len) {
	codes_handle* const h = make_handle_serialized(msg, len);
	if (h != nullptr && codes_is_defined(h, "7777") == 0) {
		codes_handle_delete(h);
		return nullptr;
	}
	return h;
}

std::uint32_t read_be32(std::string_view buf, std::size_t pos) noexcept {
	return (static_cast<std::uint32_t>(static_cast<unsigned char>(buf[pos])) << 24U) |
		   (static_cast<std::uint32_t>(static_cast<unsigned char>(buf[pos + 1])) << 16U) |
		   (static_cast<std::uint32_t>(static_cast<unsigned char>(buf[pos + 2])) << 8U) |
		   static_cast<std::uint32_t>(static_cast<unsigned char>(buf[pos + 3]));
}

// Validate GRIB2 Section 1..7 chain framing before handing untrusted bytes to ecCodes.
bool validate_grib2_sections(std::string_view msg) noexcept {
	if (msg.size() < 20U) {
		return false;
	}
	const std::size_t end_pos = msg.size() - 4U;
	std::size_t pos = 16U;
	bool saw_section = false;
	while (pos < end_pos) {
		const std::size_t remaining = end_pos - pos;
		if (remaining < 5U) {
			return false;
		}
		const std::uint32_t sec_len = read_be32(msg, pos);
		const unsigned char sec_num = static_cast<unsigned char>(msg[pos + 4U]);
		if (sec_len < 5U || sec_num < 1U || sec_num > 7U || sec_len > remaining) {
			return false;
		}
		pos += sec_len;
		saw_section = true;
	}
	return saw_section && pos == end_pos;
}

// Distinguish clean EOF from invalid/truncated GRIB messages.
enum class ScanResult : std::uint8_t { Found, End, Invalid };

ScanResult find_message(std::string_view buf, std::size_t from, std::size_t& msg_start,
						std::size_t& msg_len) noexcept {
	const std::size_t n = buf.size();
	for (std::size_t i = from; i < n && n - i >= 4U; ++i) {
		if (buf[i] == 'G' && buf[i + 1] == 'R' && buf[i + 2] == 'I' && buf[i + 3] == 'B') {
			if (n - i < 8U) {
				return ScanResult::Invalid;
			}
			const unsigned char edition = static_cast<unsigned char>(buf[i + 7U]);
			std::uint64_t len = 0;
			if (edition == 2U) {
				if (n - i < 16U) {
					return ScanResult::Invalid;
				}
				for (std::size_t b = 0; b < 8U; ++b) {
					len = (len << 8U) | static_cast<unsigned char>(buf[i + 8U + b]);
				}
			} else if (edition == 1U) {
				for (std::size_t b = 0; b < 3U; ++b) {
					len = (len << 8U) | static_cast<unsigned char>(buf[i + 4U + b]);
				}
			} else {
				continue;
			}
			const std::uint64_t min_len = (edition == 2U) ? 20ULL : 12ULL;
			if (len < min_len || len > static_cast<std::uint64_t>(n - i)) {
				return ScanResult::Invalid;
			}
			const std::size_t exact_len = static_cast<std::size_t>(len);
			const std::size_t tail = i + exact_len - 4U;
			if (buf[tail] != '7' || buf[tail + 1U] != '7' || buf[tail + 2U] != '7' ||
				buf[tail + 3U] != '7') {
				return ScanResult::Invalid;
			}
			if (edition == 2U &&
				!validate_grib2_sections(std::string_view(buf.data() + i, exact_len))) {
				return ScanResult::Invalid;
			}
			msg_start = i;
			msg_len = exact_len;
			return ScanResult::Found;
		}
	}
	return ScanResult::End;
}

bool valid_handle_and_key(const void* h, std::string_view key) noexcept {
	return h != nullptr && !key.empty() && key.find('\0') == std::string_view::npos;
}

std::optional<double> active_missing_value(codes_handle* h) noexcept {
	long bitmap_present = 0;
	const bool has_bitmap =
		codes_get_long(h, "bitmapPresent", &bitmap_present) == CODES_SUCCESS && bitmap_present != 0;
	long missing_mgmt = 0;
	const bool has_embedded_missing =
		codes_get_long(h, "missingValueManagementUsed", &missing_mgmt) == CODES_SUCCESS &&
		missing_mgmt != 0;
	if (!has_bitmap && !has_embedded_missing) {
		return std::nullopt;
	}
	double missing = 0.0;
	if (codes_get_double(h, "missingValue", &missing) != CODES_SUCCESS) {
		return std::nullopt;
	}
	return missing;
}

using OwnedCodesHandle = std::unique_ptr<codes_handle, decltype(&codes_handle_delete)>;
using OwnedCodesNearest = std::unique_ptr<codes_nearest, decltype(&codes_grib_nearest_delete)>;

double alternate_missing_sentinel(double primary) noexcept {
	return (primary == -9999.0) ? -19999.0 : -9999.0;
}

OwnedCodesHandle clone_with_missing_value(codes_handle* handle, double alt_missing) noexcept {
	OwnedCodesHandle clone(codes_handle_clone(handle), &codes_handle_delete);
	if (!clone) {
		return {nullptr, &codes_handle_delete};
	}
	if (codes_set_double(clone.get(), "missingValue", alt_missing) != CODES_SUCCESS) {
		return {nullptr, &codes_handle_delete};
	}
	return clone;
}

struct NearestQueryResult {
	std::array<double, 4> vals{};
	std::array<double, 4> dist{};
	std::array<int, 4> idx{};
	std::size_t len{0};
};

Result<NearestQueryResult> find_nearest_candidates(codes_nearest* near, codes_handle* handle,
												   double lat, double lon, unsigned long flags) {
	std::array<double, 4> lats{};
	std::array<double, 4> lons{};
	NearestQueryResult out;
	out.len = 4U;
	const int err =
		codes_grib_nearest_find(near, handle, lat, lon, flags, lats.data(), lons.data(),
								out.vals.data(), out.dist.data(), out.idx.data(), &out.len);
	if (err != CODES_SUCCESS || out.len == 0U || out.len > 4U) {
		return std::unexpected(
			Error::decode(std::string("nearest_find: ") + codes_get_error_message(err)));
	}
	return out;
}

Result<bool> probe_nearest_is_missing(codes_handle* handle, double lat, double lon, int target_idx,
									  double alt_missing) {
	const OwnedCodesHandle clone = clone_with_missing_value(handle, alt_missing);
	if (!clone) {
		return std::unexpected(
			Error::decode("Failed to disambiguate missing value on cloned handle"));
	}
	int err = 0;
	const OwnedCodesNearest probe_near(codes_grib_nearest_new(clone.get(), &err),
									   &codes_grib_nearest_delete);
	if (!probe_near || err != CODES_SUCCESS) {
		return std::unexpected(
			Error::decode(std::string("nearest_new: ") + codes_get_error_message(err)));
	}
	const Result<NearestQueryResult> found =
		find_nearest_candidates(probe_near.get(), clone.get(), lat, lon, 0);
	if (!found) {
		return std::unexpected(found.error());
	}
	for (std::size_t i = 0; i < found->len; ++i) {
		if (found->idx[i] == target_idx) {
			return !std::isfinite(found->vals[i]) || found->vals[i] == alt_missing;
		}
	}
	return std::unexpected(Error::decode("nearest_find probe index mismatch"));
}

bool grid_size_within_limit(codes_handle* h) noexcept {
	for (const char* key : {"numberOfDataPoints", "numberOfValues"}) {
		long count = 0;
		if (codes_get_long(h, key, &count) == CODES_SUCCESS) {
			if (count < 0 || std::cmp_greater(count, kMaxGridPoints)) {
				return false;
			}
		}
	}
	long ni = 0;
	long nj = 0;
	const bool has_ni = codes_get_long(h, "Ni", &ni) == CODES_SUCCESS && ni != CODES_MISSING_LONG;
	const bool has_nj = codes_get_long(h, "Nj", &nj) == CODES_SUCCESS && nj != CODES_MISSING_LONG;
	if (has_ni && (ni < 0 || std::cmp_greater(ni, kMaxGridPoints))) {
		return false;
	}
	if (has_nj && (nj < 0 || std::cmp_greater(nj, kMaxGridPoints))) {
		return false;
	}
	if (has_ni && has_nj && ni > 0 && nj > 0 &&
		static_cast<std::uint64_t>(ni) > kMaxGridPoints / static_cast<std::uint64_t>(nj)) {
		return false;
	}
	for (const char* arr_key : {"values", "pl"}) {
		std::size_t size = 0;
		if (codes_get_size(h, arr_key, &size) == CODES_SUCCESS && size > kMaxGridPoints) {
			return false;
		}
	}
	long bpv = 0;
	if (codes_get_long(h, "bitsPerValue", &bpv) == CODES_SUCCESS && bpv != CODES_MISSING_LONG) {
		if (bpv < 0 || bpv > 64L) {
			return false;
		}
	}
	return true;
}

} // namespace

// ===== GribHandle =====

GribHandle::GribHandle(void* h) noexcept : h_(h) {}

void GribHandle::reset() noexcept {
	if (nearest_ != nullptr) {
		codes_grib_nearest_delete(static_cast<codes_nearest*>(nearest_));
		nearest_ = nullptr;
	}
	if (h_ != nullptr) {
		codes_handle_delete(as_handle(h_));
		h_ = nullptr;
	}
}

GribHandle::~GribHandle() {
	reset();
}

GribHandle::GribHandle(GribHandle&& o) noexcept
	: h_(std::exchange(o.h_, nullptr)), nearest_(std::exchange(o.nearest_, nullptr)) {}

GribHandle& GribHandle::operator=(GribHandle&& o) noexcept {
	if (this != &o) {
		reset();
		h_ = std::exchange(o.h_, nullptr);
		nearest_ = std::exchange(o.nearest_, nullptr);
	}
	return *this;
}

Result<GribHandle> GribHandle::from_bytes(std::span<const std::byte> bytes) {
	if (bytes.empty()) {
		return std::unexpected(Error::decode("Empty GRIB buffer"));
	}
	const std::string_view buf(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	std::size_t start = 0;
	std::size_t len = 0;
	if (find_message(buf, 0, start, len) != ScanResult::Found) {
		return std::unexpected(Error::decode("no complete GRIB message in buffer"));
	}
	codes_handle* h = make_validated_handle(buf.data() + start, len);
	if (h == nullptr) {
		return std::unexpected(Error::decode("codes_handle_new_from_message_copy failed"));
	}
	return GribHandle(static_cast<void*>(h));
}

Result<double> GribHandle::get_double(std::string_view key) const {
	if (!valid_handle_and_key(h_, key)) {
		return std::unexpected(Error::decode("Invalid handle or key"));
	}
	double v = 0.0;
	const std::string name(key);
	const int err = codes_get_double(as_handle(h_), name.c_str(), &v);
	if (err != CODES_SUCCESS) {
		return std::unexpected(
			Error::decode("get_double " + name + ": " + codes_get_error_message(err)));
	}
	return v;
}

Result<long> GribHandle::get_long(std::string_view key) const {
	if (!valid_handle_and_key(h_, key)) {
		return std::unexpected(Error::decode("Invalid handle or key"));
	}
	long v = 0;
	const std::string name(key);
	const int err = codes_get_long(as_handle(h_), name.c_str(), &v);
	if (err != CODES_SUCCESS) {
		return std::unexpected(
			Error::decode("get_long " + name + ": " + codes_get_error_message(err)));
	}
	return v;
}

Result<std::string> GribHandle::get_string(std::string_view key) const {
	if (!valid_handle_and_key(h_, key)) {
		return std::unexpected(Error::decode("Invalid handle or key"));
	}
	const std::string name(key);
	std::size_t size = 0;
	int error = codes_get_length(as_handle(h_), name.c_str(), &size);
	if (error != CODES_SUCCESS || size > kMaxStringLength) {
		return std::unexpected(Error::decode("Could not determine valid string length"));
	}
	std::string value(size + 1U, '\0');
	size = value.size();
	error = codes_get_string(as_handle(h_), name.c_str(), value.data(), &size);
	if (error != CODES_SUCCESS) {
		return std::unexpected(Error::decode(codes_get_error_message(error)));
	}
	value.resize(std::strlen(value.c_str()));
	return value;
}

Result<std::vector<double>> GribHandle::values() const {
	if (h_ == nullptr) {
		return std::unexpected(Error::decode("Handle not initialized"));
	}
	codes_handle* const handle = as_handle(h_);
	if (!grid_size_within_limit(handle)) {
		return std::unexpected(Error::decode("GRIB grid size exceeds safety limit"));
	}
	std::size_t size = 0;
	int err = codes_get_size(handle, "values", &size);
	if (err != CODES_SUCCESS) {
		return std::unexpected(
			Error::decode(std::string("get_size values: ") + codes_get_error_message(err)));
	}
	if (size > kMaxGridPoints) {
		return std::unexpected(Error::decode("GRIB grid size exceeds safety limit"));
	}
	if (size == 0U) {
		return std::vector<double>{};
	}
	std::vector<double> v(size);
	err = codes_get_double_array(handle, "values", v.data(), &size);
	if (err != CODES_SUCCESS) {
		return std::unexpected(
			Error::decode(std::string("get_double_array values: ") + codes_get_error_message(err)));
	}
	v.resize(size);
	if (const std::optional<double> missing = active_missing_value(handle)) {
		const bool saw_sentinel =
			std::ranges::any_of(v, [m = *missing](double sample) { return sample == m; });
		if (saw_sentinel) {
			const double alt_missing = alternate_missing_sentinel(*missing);
			const OwnedCodesHandle clone = clone_with_missing_value(handle, alt_missing);
			if (!clone) {
				return std::unexpected(
					Error::decode("Failed to disambiguate missing values on cloned handle"));
			}
			std::vector<double> probe(v.size());
			std::size_t probe_size = probe.size();
			err = codes_get_double_array(clone.get(), "values", probe.data(), &probe_size);
			if (err != CODES_SUCCESS || probe_size != v.size()) {
				return std::unexpected(Error::decode(std::string("get_double_array values: ") +
													 codes_get_error_message(err)));
			}
			const double qnan = std::numeric_limits<double>::quiet_NaN();
			for (std::size_t i = 0; i < v.size(); ++i) {
				if (v[i] == *missing && probe[i] == alt_missing) {
					v[i] = qnan;
				}
			}
		}
	}
	return v;
}

Result<double> GribHandle::nearest(double lat, double lon) const {
	if (h_ == nullptr || !std::isfinite(lat) || lat < -90.0 || lat > 90.0 || !std::isfinite(lon)) {
		return std::unexpected(Error::decode("Invalid handle or coordinates"));
	}
	codes_handle* const handle = as_handle(h_);
	if (!grid_size_within_limit(handle)) {
		return std::unexpected(Error::decode("GRIB grid size exceeds safety limit"));
	}
	lon = std::fmod(lon, 360.0);
	if (lon < 0.0) {
		lon += 360.0;
	}
	if (lon >= 360.0) {
		lon = 0.0;
	}
	int err = 0;
	if (nearest_ == nullptr) {
		codes_nearest* created = codes_grib_nearest_new(handle, &err);
		if (created == nullptr || err != CODES_SUCCESS) {
			if (created != nullptr) {
				codes_grib_nearest_delete(created);
			}
			return std::unexpected(
				Error::decode(std::string("nearest_new: ") + codes_get_error_message(err)));
		}
		nearest_ = created;
	}
	codes_nearest* const near = static_cast<codes_nearest*>(nearest_);

	const Result<NearestQueryResult> found = find_nearest_candidates(
		near, handle, lat, lon, CODES_NEAREST_SAME_GRID | CODES_NEAREST_SAME_DATA);
	if (!found) {
		return std::unexpected(found.error());
	}
	std::optional<std::size_t> best;
	for (std::size_t i = 0; i < found->len; ++i) {
		if (!std::isfinite(found->dist[i]) || found->dist[i] < 0.0) {
			continue;
		}
		if (!best.has_value() || found->dist[i] < found->dist[*best]) {
			best = i;
		}
	}
	if (!best.has_value()) {
		return std::unexpected(Error::decode("nearest_find returned no valid grid distances"));
	}
	const double value = found->vals[*best];
	if (!std::isfinite(value)) {
		return std::unexpected(Error::decode("Nearest grid point value is non-finite"));
	}
	if (const std::optional<double> missing = active_missing_value(handle)) {
		if (value == *missing) {
			const double alt_missing = alternate_missing_sentinel(*missing);
			const Result<bool> is_missing =
				probe_nearest_is_missing(handle, lat, lon, found->idx[*best], alt_missing);
			if (!is_missing) {
				return std::unexpected(is_missing.error());
			}
			if (*is_missing) {
				return std::unexpected(Error::decode("Nearest grid point is masked or missing"));
			}
		}
	}
	return value;
}

// ===== GribFile =====

GribFile::~GribFile() = default;

GribFile::GribFile(GribFile&& o) noexcept : buf_(std::move(o.buf_)), pos_(o.pos_) {
	o.pos_ = 0;
}

GribFile& GribFile::operator=(GribFile&& o) noexcept {
	if (this != &o) {
		buf_ = std::move(o.buf_);
		pos_ = o.pos_;
		o.pos_ = 0;
	}
	return *this;
}

Result<GribFile> GribFile::open(std::span<const std::byte> bytes) {
	GribFile f;
	if (!bytes.empty()) {
		f.buf_.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	}
	f.pos_ = 0;
	return f;
}

Result<std::optional<GribHandle>> GribFile::next() {
	std::size_t start = 0;
	std::size_t len = 0;
	const ScanResult scan = find_message(buf_, pos_, start, len);
	if (scan == ScanResult::Invalid) {
		return std::unexpected(Error::decode("Incomplete or invalid GRIB message"));
	}
	if (scan == ScanResult::End) {
		return std::optional<GribHandle>{};
	}
	codes_handle* const h = make_validated_handle(buf_.data() + start, len);
	pos_ = start + len;
	if (h == nullptr) {
		return std::unexpected(Error::decode("codes_handle_new_from_message_copy failed"));
	}
	return std::optional<GribHandle>(GribHandle(static_cast<void*>(h)));
}

} // namespace grib
