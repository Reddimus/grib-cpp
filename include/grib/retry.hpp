// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file retry.hpp
/// @brief Exponential backoff retry policy and RetryingClient wrapper.

#include "grib/error.hpp"
#include "grib/http_client.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>
#include <thread>

namespace grib {

/// Retry policy configuration with exponential backoff and jitter.
///
/// Fields are ordered for compact alignment.
struct RetryPolicy {
	std::chrono::milliseconds initial_delay{500}; ///< Base delay before the first retry
	std::chrono::milliseconds max_delay{30000};	  ///< Upper clamp on computed retry delay
	double backoff_multiplier{2.0};				  ///< Per-attempt exponential growth factor
	double jitter_factor{0.1};					  ///< Symmetric random jitter fraction in `[0, 1]`
	std::uint8_t max_attempts{3};				  ///< Total attempts including initial call
	bool retry_on_network_error{true};			  ///< Retry NetworkError and Timeout failures
	bool retry_on_rate_limit{true};				  ///< Retry HTTP 429 / RateLimited responses
	bool retry_on_server_error{true};			  ///< Retry HTTP 5xx / ServerError responses
};

/// Summary metadata for a retry sequence.
struct RetryResult {
	std::chrono::milliseconds total_delay{0}; ///< Cumulative backoff time slept
	std::uint8_t attempts_made{0};			  ///< Number of attempts executed
	bool succeeded{false};					  ///< True if an attempt succeeded
};

/// Determine whether an HTTP response should be retried under @p policy.
/// @param response Completed HTTP response.
/// @param policy Retry policy flags.
/// @return True if the status code is eligible for retry.
[[nodiscard]] inline bool should_retry(const HttpResponse& response,
									   const RetryPolicy& policy) noexcept {
	if (policy.retry_on_rate_limit && response.status_code == 429) {
		return true;
	}
	if (policy.retry_on_server_error && response.status_code >= 500 && response.status_code < 600) {
		return true;
	}
	return false;
}

/// Determine whether a structured Error should be retried under @p policy.
/// @param error Failure returned by an attempt.
/// @param policy Retry policy flags.
/// @return True if the error category is eligible for retry.
[[nodiscard]] inline bool should_retry(const Error& error, const RetryPolicy& policy) noexcept {
	if (policy.retry_on_network_error && error.code == ErrorCode::NetworkError) {
		return true;
	}
	if (policy.retry_on_network_error && error.code == ErrorCode::Timeout) {
		return true;
	}
	if (policy.retry_on_rate_limit && error.code == ErrorCode::RateLimited) {
		return true;
	}
	if (policy.retry_on_server_error && error.code == ErrorCode::ServerError) {
		return true;
	}
	return false;
}

/// Compute the bounded backoff delay with jitter for 1-based retry @p attempt.
/// @param attempt 1-based attempt number that just failed.
/// @param policy Retry policy controlling growth, clamping, and jitter.
/// @return Clamped sleep duration in milliseconds.
[[nodiscard]] inline std::chrono::milliseconds calculate_retry_delay(std::uint8_t attempt,
																	 const RetryPolicy& policy) {
	const std::chrono::milliseconds maximum =
		std::max(policy.max_delay, std::chrono::milliseconds::zero());
	const double max_ms = static_cast<double>(maximum.count());
	double delay_ms = static_cast<double>(
		std::clamp(policy.initial_delay, std::chrono::milliseconds::zero(), maximum).count());
	const double multiplier =
		std::isfinite(policy.backoff_multiplier) ? std::max(policy.backoff_multiplier, 0.0) : 1.0;
	for (std::uint8_t i = 1; i < attempt; ++i) {
		delay_ms = std::min(delay_ms * multiplier, max_ms);
	}
	const double spread =
		std::isfinite(policy.jitter_factor) ? std::clamp(policy.jitter_factor, 0.0, 1.0) : 0.0;
	if (spread > 0.0) {
		static thread_local std::mt19937 rng{std::random_device{}()};
		std::uniform_real_distribution<double> jitter(1.0 - spread, 1.0 + spread);
		delay_ms *= jitter(rng);
	}
	// Comparing before conversion also handles overflow and rounded INT64_MAX.
	if (!std::isfinite(delay_ms) || delay_ms >= max_ms) {
		return maximum;
	}
	return std::chrono::milliseconds{static_cast<std::int64_t>(delay_ms)};
}

/// Execute an HTTP callable with automatic retries according to @p policy.
/// @tparam Operation Nullary callable returning `Result<HttpResponse>`.
/// @param operation Request callable to invoke per attempt.
/// @param policy Retry configuration.
/// @return Final response or error once succeeded or attempts are exhausted.
template <typename Operation>
[[nodiscard]] Result<HttpResponse> with_retry(Operation&& operation, const RetryPolicy& policy) {
	for (std::uint8_t attempt = 1; attempt <= policy.max_attempts; ++attempt) {
		Result<HttpResponse> result = operation();
		const bool retryable = result.has_value() ? should_retry(*result, policy)
												  : should_retry(result.error(), policy);
		if (retryable && attempt < policy.max_attempts) {
			std::this_thread::sleep_for(calculate_retry_delay(attempt, policy));
			continue;
		}
		return result;
	}

	return std::unexpected(Error::network("Max retry attempts exceeded"));
}

/// Non-owning wrapper around @ref HttpClient that retries transient failures.
class RetryingClient {
public:
	/// Wrap an existing HttpClient with retry behavior.
	/// @param client Non-owning reference to the underlying HttpClient.
	/// @param policy Backoff and retry eligibility policy.
	RetryingClient(HttpClient& client, RetryPolicy policy = {});

	/// Make a full HTTP GET request with retries.
	/// @param path Absolute URL or relative path.
	/// @return HTTP response or final Error.
	[[nodiscard]] Result<HttpResponse> get(std::string_view path);

	/// Make a validated byte-range HTTP GET request with retries.
	/// @param path Absolute URL or relative path.
	/// @param offset Starting byte offset (inclusive).
	/// @param length Byte count (0 for open-ended range).
	/// @return HTTP response or final Error.
	[[nodiscard]] Result<HttpResponse> get_range(std::string_view path, std::uint64_t offset,
												 std::uint64_t length);

	/// Return the current retry policy.
	/// @return Reference to the active RetryPolicy.
	[[nodiscard]] const RetryPolicy& policy() const noexcept;

	/// Replace the active retry policy.
	/// @param policy New RetryPolicy to apply to subsequent requests.
	void set_policy(RetryPolicy policy) noexcept;

private:
	HttpClient& client_;
	RetryPolicy policy_;
};

} // namespace grib
