// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace grib::bench {

struct AllocSnapshot {
	std::uint64_t allocations{0};
	std::uint64_t bytes{0};
};

void reset_alloc_counters() noexcept;
[[nodiscard]] AllocSnapshot snapshot_alloc_counters() noexcept;

} // namespace grib::bench
