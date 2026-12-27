// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file http_client.hpp
/// @brief GET and validated HTTP byte-range client backed by libcurl.

#include "grib/error.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace grib {

/// Raw HTTP response returned by HttpClient.
///
/// `body` stores arbitrary binary bytes (GRIB2 messages are binary) inside a
/// `std::string` byte buffer.
struct HttpResponse {
	std::int16_t status_code{0}; ///< HTTP status code (100-599)
	/// Raw response payload bytes
	std::string body{}; // NOLINT(readability-redundant-member-init)
	/// Response header name/value pairs
	std::vector<std::pair<std::string, std::string>>
		headers{}; // NOLINT(readability-redundant-member-init)
};

/// Configuration for HttpClient.
///
/// `base_url` is empty by default because grib-cpp callers usually pass
/// fully-qualified NOMADS or public S3 URLs to @ref HttpClient::get and
/// @ref HttpClient::get_range.
struct HttpClientConfig {
	/// Optional URL prefix for relative paths
	std::string base_url{};					  // NOLINT(readability-redundant-member-init)
	std::string user_agent{"grib-cpp/0.3.1"}; ///< HTTP User-Agent header value
	std::chrono::seconds timeout{120};		  ///< Total request timeout
	bool verify_ssl{true};					  ///< Verify TLS peer certificates and hostnames
	/// Maximum decompressed final body size in bytes (0 disables this limit).
	/// Discarded redirect bodies have a separate 1 MiB limit per request.
	std::size_t max_response_bytes{64 * 1024 * 1024};
};

/// GET-only HTTP client for anonymous public GRIB buckets and NOMADS servers.
///
/// Anonymous public S3 and NOMADS endpoints require no request signing, so
/// plain HTTPS GET with `CURLOPT_RANGE` suffices without an S3 SDK dependency.
///
/// @note Thread Safety: NOT thread-safe. The underlying libcurl easy handle is
/// shared across requests; use one HttpClient instance per thread.
class HttpClient {
public:
	/// Construct a client.
	/// @param config Client transport, timeout, TLS, and response-size settings.
	explicit HttpClient(HttpClientConfig config);
	/// Release the underlying libcurl easy handle.
	~HttpClient();

	/// Move-construct an HttpClient. Moved-from instances fail requests cleanly.
	HttpClient(HttpClient&&) noexcept;
	/// Move-assign an HttpClient.
	/// @return Reference to `*this`.
	HttpClient& operator=(HttpClient&&) noexcept;

	HttpClient(const HttpClient&) = delete;
	HttpClient& operator=(const HttpClient&) = delete;

	/// Perform a full HTTP GET request.
	/// @param path Absolute URL, or path appended to @ref HttpClientConfig::base_url.
	/// @return Raw HTTP response or transport/validation Error.
	[[nodiscard]] Result<HttpResponse> get(std::string_view path) const;

	/// Perform a validated HTTP byte-range GET (`Range: bytes=offset-end`).
	///
	/// Verifies overflow-free range bounds, HTTP 206 Partial Content (failing if
	/// the server ignores `Range` with 200), a single valid `Content-Range`
	/// header matching the requested byte span, and exact body length.
	///
	/// @param path Absolute URL, or path appended to @ref HttpClientConfig::base_url.
	/// @param offset First byte index (inclusive).
	/// @param length Number of bytes to fetch; 0 requests an open-ended range (`offset-`).
	/// @return Validated HTTP response or Error.
	[[nodiscard]] Result<HttpResponse> get_range(std::string_view path, std::uint64_t offset,
												 std::uint64_t length) const;

	/// Return the immutable client configuration (safe on moved-from instances).
	/// @return Reference to the active HttpClientConfig.
	[[nodiscard]] const HttpClientConfig& config() const noexcept;

private:
	[[nodiscard]] Result<HttpResponse> perform(std::string_view path, const char* range) const;
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace grib
