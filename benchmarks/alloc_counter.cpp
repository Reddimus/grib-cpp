// Copyright (c) 2026 PredictionMarketsAI
// SPDX-License-Identifier: MIT
//
// Separate translation unit for global operator new/delete benchmark counters
// so callers do not inline mismatched allocation/deallocation pairs under LTO
// or GCC 15 -Werror=mismatched-new-delete.

#include "alloc_counter.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GRIB_BENCH_HAS_SANITIZER 1
#elif __has_feature(thread_sanitizer)
#define GRIB_BENCH_HAS_SANITIZER 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define GRIB_BENCH_HAS_SANITIZER 1
#endif

namespace grib::bench {
namespace {

thread_local std::uint64_t g_alloc_count = 0;
thread_local std::uint64_t g_alloc_bytes = 0;

void record_alloc(std::size_t size) noexcept {
	++g_alloc_count;
	g_alloc_bytes += static_cast<std::uint64_t>(size);
}

#ifndef GRIB_BENCH_HAS_SANITIZER
void* alloc_unaligned(std::size_t size) noexcept {
	const std::size_t actual = size == 0 ? 1U : size;
	void* ptr = std::malloc(actual);
	if (ptr != nullptr) {
		record_alloc(actual);
	}
	return ptr;
}

void* alloc_aligned(std::size_t size, std::align_val_t alignment) noexcept {
	const std::size_t actual = size == 0 ? 1U : size;
	const std::size_t align = std::max(static_cast<std::size_t>(alignment), sizeof(void*));
	void* ptr = nullptr;
#ifdef _WIN32
	ptr = _aligned_malloc(actual, align);
#else
	if (posix_memalign(&ptr, align, actual) != 0) {
		ptr = nullptr;
	}
#endif
	if (ptr != nullptr) {
		record_alloc(actual);
	}
	return ptr;
}

void free_aligned(void* ptr) noexcept {
#ifdef _WIN32
	_aligned_free(ptr);
#else
	std::free(ptr);
#endif
}
#endif

} // namespace

void reset_alloc_counters() noexcept {
	g_alloc_count = 0;
	g_alloc_bytes = 0;
}

AllocSnapshot snapshot_alloc_counters() noexcept {
	return AllocSnapshot{.allocations = g_alloc_count, .bytes = g_alloc_bytes};
}

} // namespace grib::bench

#ifndef GRIB_BENCH_HAS_SANITIZER

void* operator new(std::size_t size) {
	void* ptr = grib::bench::alloc_unaligned(size);
	if (ptr == nullptr) {
		throw std::bad_alloc();
	}
	return ptr;
}

void* operator new[](std::size_t size) {
	return ::operator new(size);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
	return grib::bench::alloc_unaligned(size);
}

void* operator new[](std::size_t size, const std::nothrow_t& tag) noexcept {
	return ::operator new(size, tag);
}

void operator delete(void* ptr) noexcept {
	std::free(ptr);
}

void operator delete[](void* ptr) noexcept {
	std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
	std::free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept {
	std::free(ptr);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept {
	std::free(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept {
	std::free(ptr);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
	void* ptr = grib::bench::alloc_aligned(size, alignment);
	if (ptr == nullptr) {
		throw std::bad_alloc();
	}
	return ptr;
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
	return ::operator new(size, alignment);
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
	return grib::bench::alloc_aligned(size, alignment);
}

void* operator new[](std::size_t size, std::align_val_t alignment,
					 const std::nothrow_t& tag) noexcept {
	return ::operator new(size, alignment, tag);
}

void operator delete(void* ptr, std::align_val_t) noexcept {
	grib::bench::free_aligned(ptr);
}

void operator delete[](void* ptr, std::align_val_t) noexcept {
	grib::bench::free_aligned(ptr);
}

void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept {
	grib::bench::free_aligned(ptr);
}

void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept {
	grib::bench::free_aligned(ptr);
}

void operator delete(void* ptr, std::align_val_t, const std::nothrow_t&) noexcept {
	grib::bench::free_aligned(ptr);
}

void operator delete[](void* ptr, std::align_val_t, const std::nothrow_t&) noexcept {
	grib::bench::free_aligned(ptr);
}

#endif
