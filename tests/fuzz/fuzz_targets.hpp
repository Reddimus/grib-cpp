// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <span>

namespace grib::fuzz {

void fuzz_grib_handle_input(std::span<const std::byte> data);
void fuzz_grib_sidecar_input(std::span<const std::byte> data);

} // namespace grib::fuzz
