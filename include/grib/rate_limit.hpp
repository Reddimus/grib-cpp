// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

/// @file rate_limit.hpp
/// @brief Thread-safe token bucket rate limiter for outbound GRIB requests.

#include "grib/error.hpp"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>

namespace grib {

/// Thread-safe token bucket rate limiter.
///
/// Defaults allow a 10-request burst and refill one token every 100 ms.
class RateLimiter {
public:
	/// Configuration parameters for RateLimiter.
	struct Config {
		std::uint16_t max_tokens = 10;					///< Maximum tokens (burst capacity)
		std::chrono::milliseconds refill_interval{100}; ///< Time to add one token (100ms = 600/min)
		std::uint16_t initial_tokens = 10;				///< Starting token count
		/// Max wait time for acquire()
		std::optional<std::chrono::milliseconds> max_wait{std::nullopt};
	};

	/// Construct a rate limiter with sanitized bounds.
	/// @param config Burst capacity, refill interval, initial tokens, and wait limit.
	explicit RateLimiter(Config config);

	/// Try to acquire one token without blocking.
	/// @return True if a token was consumed, false if empty.
	[[nodiscard]] bool try_acquire() noexcept;

	/// Acquire one token, blocking up to @ref Config::max_wait when configured.
	/// @return True if acquired, false if @ref Config::max_wait elapsed first.
	[[nodiscard]] bool acquire();

	/// Acquire one token, blocking for at most @p max_wait.
	/// @param max_wait Upper bound on blocking wait duration.
	/// @return True if acquired before the deadline, false otherwise.
	[[nodiscard]] bool acquire_for(std::chrono::milliseconds max_wait);

	/// Return the current number of available tokens after refilling.
	/// @return Available token count in `[0, Config::max_tokens]`.
	[[nodiscard]] std::uint16_t available_tokens() const noexcept;

	/// Reset the token count to @ref Config::initial_tokens and restart the refill clock.
	void reset() noexcept;

	/// Return the active (sanitized) configuration.
	/// @return Reference to the active Config.
	[[nodiscard]] const Config& config() const noexcept;

private:
	using Clock = std::chrono::steady_clock;
	[[nodiscard]] bool acquire_until(std::optional<Clock::time_point> deadline);
	[[nodiscard]] std::optional<Clock::duration> take_or_wait_time() noexcept;
	void refill() noexcept;

	Config config_;
	mutable std::mutex mutex_;
	std::uint16_t tokens_;
	std::chrono::steady_clock::time_point last_refill_;
};

/// RAII wrapper that acquires a token from a @ref RateLimiter on construction.
class ScopedRateLimit {
public:
	/// Block to acquire a token on construction.
	/// @param limiter Target RateLimiter to acquire from.
	explicit ScopedRateLimit(RateLimiter& limiter);

	/// @return True if token acquisition succeeded.
	[[nodiscard]] bool acquired() const noexcept;

	/// Explicit boolean conversion returning @ref acquired().
	explicit operator bool() const noexcept;

private:
	bool acquired_;
};

} // namespace grib
