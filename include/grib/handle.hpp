// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file handle.hpp
/// @brief RAII C++23 wrapper over the private static ecCodes C handle API.
///
/// Owns ecCodes handles and exposes typed Result accessors without exposing
/// `<eccodes.h>` to public consumers. Decoder support depends on the pinned
/// static ecCodes/MEMFS build and enabled packing libraries.

#include "grib/error.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace grib {

/// Owns a decoded GRIB message and its lazily cached nearest-point search state.
///
/// Move-only; externally synchronize concurrent access to the same instance.
/// Separate GribHandle instances can be decoded concurrently across threads.
class GribHandle {
public:
	/// Decode the first valid GRIB message in @p bytes.
	///
	/// Validates GRIB framing (including GRIB2 section lengths and `7777` end
	/// marker) before copying the message into ecCodes, so @p bytes need not
	/// outlive the returned handle.
	///
	/// @param bytes Binary buffer containing one or more GRIB messages.
	/// @return Owned GribHandle or DecodeError on empty, truncated, or corrupt input.
	[[nodiscard]] static Result<GribHandle> from_bytes(std::span<const std::byte> bytes);

	/// Destroy the cached nearest-point handle and underlying ecCodes handle.
	~GribHandle();
	/// Move-construct a GribHandle, leaving the source empty.
	GribHandle(GribHandle&&) noexcept;
	/// Move-assign a GribHandle, releasing any previously owned resources.
	/// @return Reference to `*this`.
	GribHandle& operator=(GribHandle&&) noexcept;
	GribHandle(const GribHandle&) = delete;
	GribHandle& operator=(const GribHandle&) = delete;

	/// Read a floating-point GRIB key by name.
	/// @param key ecCodes key name (must not contain embedded NUL bytes).
	/// @return Decoded value or DecodeError.
	[[nodiscard]] Result<double> get_double(std::string_view key) const;

	/// Read a signed integer GRIB key by name.
	/// @param key ecCodes key name (must not contain embedded NUL bytes).
	/// @return Decoded value or DecodeError.
	[[nodiscard]] Result<long> get_long(std::string_view key) const;

	/// Read a string GRIB key by name.
	/// @param key ecCodes key name (must not contain embedded NUL bytes).
	/// @return Decoded string or DecodeError.
	[[nodiscard]] Result<std::string> get_string(std::string_view key) const;

	/// Decode the full grid value array (`"values"`).
	///
	/// When the GRIB message carries a bitmap (`bitmapPresent != 0`) or complex-packing
	/// embedded missing values (`missingValueManagementUsed != 0`), masked grid cells
	/// equal to the message's `missingValue` sentinel are normalized to quiet `NaN` so
	/// callers never mistake sentinel placeholders for physical values.
	///
	/// @return Decoded grid values or DecodeError.
	[[nodiscard]] Result<std::vector<double>> values() const;

	/// Extract the value at the grid point nearest to (@p lat, @p lon).
	///
	/// Normalizes longitudes modulo 360 degrees into `[0, 360)`. Fails with
	/// DecodeError when the nearest grid point is masked/missing or non-finite.
	///
	/// @param lat Latitude in degrees within `[-90, 90]`.
	/// @param lon Longitude in degrees (finite; wrapped into `[0, 360)`).
	/// @return Finite grid value at the nearest cell, or DecodeError.
	[[nodiscard]] Result<double> nearest(double lat, double lon) const;

private:
	explicit GribHandle(void* h) noexcept;
	void reset() noexcept;

	void* h_{nullptr};				 // codes_handle*
	mutable void* nearest_{nullptr}; // codes_nearest*; destroyed before h_

	friend class GribFile;
};

/// Sequential iterator over one or more GRIB messages stored in a byte buffer.
///
/// Move-only; owns a private copy of the input byte buffer and distinguishes
/// clean end-of-buffer (`std::nullopt`) from truncated or corrupt messages
/// (`ErrorCode::DecodeError`).
class GribFile {
public:
	/// Open a multi-message GRIB buffer by taking an owned copy of @p bytes.
	/// @param bytes Raw GRIB byte buffer (may be empty or hold concatenated messages).
	/// @return Opened GribFile iterator.
	[[nodiscard]] static Result<GribFile> open(std::span<const std::byte> bytes);

	/// Destroy the GribFile buffer.
	~GribFile();
	/// Move-construct a GribFile iterator.
	GribFile(GribFile&&) noexcept;
	/// Move-assign a GribFile iterator.
	/// @return Reference to `*this`.
	GribFile& operator=(GribFile&&) noexcept;
	GribFile(const GribFile&) = delete;
	GribFile& operator=(const GribFile&) = delete;

	/// Decode and return the next GRIB message, or `std::nullopt` at clean EOF.
	/// @return Next message handle, `std::nullopt` at end of buffer, or DecodeError.
	[[nodiscard]] Result<std::optional<GribHandle>> next();

private:
	GribFile() = default;
	std::string buf_;
	std::size_t pos_{0};
};

} // namespace grib
