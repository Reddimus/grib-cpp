// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file error.hpp
/// @brief Error codes, structured error values, and Result alias for grib-cpp.

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace grib {

/// Error codes for grib-cpp SDK operations.
enum class ErrorCode : std::uint8_t {
	Ok = 0,			 ///< Operation succeeded
	NetworkError,	 ///< Transport or HTTP protocol error
	RateLimited,	 ///< Upstream returned HTTP 429 Too Many Requests
	ServerError,	 ///< Upstream returned an HTTP 5xx server error
	NotFound,		 ///< Requested resource was not found
	InvalidRequest,	 ///< Caller supplied invalid parameters or exceeded size bounds
	ParseError,		 ///< Sidecar inventory or header failed validation
	Timeout,		 ///< Request exceeded configured timeout
	DecodeError,	 ///< ecCodes failed to decode or extract from a GRIB message
	FeedUnavailable, ///< HTTP 404 — model cycle/file not posted yet
	Unknown			 ///< Unclassified error
};

/// Convert an ErrorCode enumerator to its symbolic string name.
/// @param code Error code to format.
/// @return Symbolic name of @p code.
[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
	switch (code) {
		case ErrorCode::Ok:
			return "Ok";
		case ErrorCode::NetworkError:
			return "NetworkError";
		case ErrorCode::RateLimited:
			return "RateLimited";
		case ErrorCode::ServerError:
			return "ServerError";
		case ErrorCode::NotFound:
			return "NotFound";
		case ErrorCode::InvalidRequest:
			return "InvalidRequest";
		case ErrorCode::ParseError:
			return "ParseError";
		case ErrorCode::Timeout:
			return "Timeout";
		case ErrorCode::DecodeError:
			return "DecodeError";
		case ErrorCode::FeedUnavailable:
			return "FeedUnavailable";
		case ErrorCode::Unknown:
			return "Unknown";
	}
	return "Unknown";
}

/// Structured error returned by SDK operations.
struct Error {
	ErrorCode code{ErrorCode::Ok}; ///< Category of the failure
	std::string message;		   ///< Human-readable diagnostic message
	int http_status{0};			   ///< HTTP status code when applicable (0 otherwise)
	std::string detail;			   ///< Optional upstream response excerpt (up to 256 bytes)

	/// @return True when @ref code equals ErrorCode::Ok.
	[[nodiscard]] constexpr bool is_ok() const noexcept { return code == ErrorCode::Ok; }

	/// Construct a success sentinel Error.
	/// @return Error with ErrorCode::Ok.
	[[nodiscard]] static Error ok() noexcept {
		return {.code = ErrorCode::Ok, .message = {}, .http_status = 0, .detail = {}};
	}

	/// Construct a NetworkError.
	/// @param msg Diagnostic message.
	/// @return Structured NetworkError.
	[[nodiscard]] static Error network(std::string msg) {
		return {.code = ErrorCode::NetworkError,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct a ParseError.
	/// @param msg Diagnostic message.
	/// @return Structured ParseError.
	[[nodiscard]] static Error parse(std::string msg) {
		return {.code = ErrorCode::ParseError,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct a NotFound error.
	/// @param msg Diagnostic message.
	/// @return Structured NotFound error.
	[[nodiscard]] static Error not_found(std::string msg) {
		return {
			.code = ErrorCode::NotFound, .message = std::move(msg), .http_status = 0, .detail = {}};
	}

	/// Construct a RateLimited error.
	/// @param msg Diagnostic message.
	/// @return Structured RateLimited error.
	[[nodiscard]] static Error rate_limited(std::string msg) {
		return {.code = ErrorCode::RateLimited,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct a ServerError.
	/// @param msg Diagnostic message.
	/// @return Structured ServerError.
	[[nodiscard]] static Error server(std::string msg) {
		return {.code = ErrorCode::ServerError,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct an InvalidRequest error.
	/// @param msg Diagnostic message.
	/// @return Structured InvalidRequest error.
	[[nodiscard]] static Error invalid_request(std::string msg) {
		return {.code = ErrorCode::InvalidRequest,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct a Timeout error.
	/// @param msg Diagnostic message.
	/// @return Structured Timeout error.
	[[nodiscard]] static Error timeout(std::string msg) {
		return {
			.code = ErrorCode::Timeout, .message = std::move(msg), .http_status = 0, .detail = {}};
	}

	/// Construct a DecodeError.
	/// @param msg Diagnostic message.
	/// @return Structured DecodeError.
	[[nodiscard]] static Error decode(std::string msg) {
		return {.code = ErrorCode::DecodeError,
				.message = std::move(msg),
				.http_status = 0,
				.detail = {}};
	}

	/// Construct a FeedUnavailable (HTTP 404) error.
	/// @param msg Diagnostic message.
	/// @return Structured FeedUnavailable error with http_status 404.
	[[nodiscard]] static Error feed_unavailable(std::string msg) {
		return {.code = ErrorCode::FeedUnavailable,
				.message = std::move(msg),
				.http_status = 404,
				.detail = {}};
	}

	/// Map an HTTP response status code and body excerpt to a structured Error.
	/// @param status HTTP status code returned by the server.
	/// @param body Raw HTTP response body (first 256 bytes retained in @ref detail).
	/// @return Structured Error matching @p status.
	[[nodiscard]] static Error from_response(int status, const std::string& body);
};

/// Result alias for fallible SDK operations.
template <typename T>
using Result = std::expected<T, Error>;

} // namespace grib
