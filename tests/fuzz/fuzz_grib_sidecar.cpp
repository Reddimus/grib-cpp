// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT

#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_targets.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
	const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(data), size);
	grib::fuzz::fuzz_grib_sidecar_input(bytes);
	return 0;
}
