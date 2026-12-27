# grib-cpp - Root Makefile
# Wraps CMake for convenient day-to-day workflow

BUILD_DIR ?= build
BUILD_TYPE ?= Release
CMAKE_ARGS ?=
CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy
CPP_AUTO_AUDIT := python3 tools/cpp_auto_audit.py
CMAKE := cmake
NPROC := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

.PHONY: all build debug test lint tidy docs bench clean configure help format pre-commit \
	install-hooks coverage consumers lint-md format-md run-nomads-idx run-ecmwf-index

# Default target
all: build

# Configure CMake (if needed)
configure:
	@mkdir -p $(BUILD_DIR)
	@cd $(BUILD_DIR) && $(CMAKE) .. -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) -DCMAKE_EXPORT_COMPILE_COMMANDS=ON $(CMAKE_ARGS)

# Build all targets
build: configure
	@$(CMAKE) --build $(BUILD_DIR) -j$(NPROC)

# Debug build
debug:
	@$(MAKE) build BUILD_DIR=build-debug BUILD_TYPE=Debug

# Run tests
test: build
	@cd $(BUILD_DIR) && ctest --output-on-failure --no-tests=error --parallel "$(or $(CTEST_PARALLEL_LEVEL),$(NPROC))"

# Run linting (clang-format check + cpp_auto_audit)
lint:
	@if command -v $(CLANG_FORMAT) >/dev/null 2>&1; then \
		echo "Checking code formatting..."; \
		find src include tests examples benchmarks \( -name '*.cpp' -o -name '*.hpp' \) -print0 2>/dev/null | \
			xargs -0 $(CLANG_FORMAT) --dry-run --Werror && \
		echo "Format check passed."; \
	else \
		echo "$(CLANG_FORMAT) not found. Install clang-format to run lint."; \
		exit 1; \
	fi
	$(CPP_AUTO_AUDIT)

# Format code in place
format:
	@if command -v $(CLANG_FORMAT) >/dev/null 2>&1; then \
		echo "Formatting code..."; \
		find src include tests examples benchmarks \( -name '*.cpp' -o -name '*.hpp' \) -print0 2>/dev/null | \
			xargs -0 $(CLANG_FORMAT) -i; \
		echo "Done"; \
	else \
		echo "$(CLANG_FORMAT) not found. Install clang-format to format code."; \
		exit 1; \
	fi

# Run clang-tidy across SDK sources and examples
tidy: build
	@if command -v $(CLANG_TIDY) >/dev/null 2>&1; then \
		echo "Running clang-tidy..."; \
		find src examples -name '*.cpp' -print0 | \
			xargs -0 $(CLANG_TIDY) -p $(BUILD_DIR); \
		echo "clang-tidy passed."; \
	else \
		echo "$(CLANG_TIDY) not found. Install clang-tidy to run static analysis."; \
		exit 1; \
	fi

# Build Doxygen API documentation (zero-warning gate)
docs:
	@doxygen docs/Doxyfile

# Build and dry-run benchmarks
bench:
	@$(CMAKE) -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DGRIB_BUILD_BENCHMARKS=ON -DGRIB_BUILD_TESTS=OFF -DGRIB_BUILD_EXAMPLES=OFF $(CMAKE_ARGS)
	@$(CMAKE) --build build-bench --target grib_bench -j$(NPROC)
	@./build-bench/benchmarks/grib_bench --benchmark_dry_run=true

# Code coverage (requires lcov)
coverage:
	@mkdir -p build-coverage
	@cd build-coverage && $(CMAKE) .. -DCMAKE_BUILD_TYPE=Debug -DGRIB_ENABLE_COVERAGE=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
	@$(CMAKE) --build build-coverage -j$(NPROC)
	@cd build-coverage && ctest --output-on-failure --no-tests=error
	@lcov --capture --directory build-coverage --output-file build-coverage/coverage.info --ignore-errors mismatch
	@lcov --remove build-coverage/coverage.info '/usr/*' '*/build-coverage/_deps/*' --output-file build-coverage/coverage_filtered.info --ignore-errors unused
	@genhtml build-coverage/coverage_filtered.info --output-directory build-coverage/coverage-report
	@echo "Coverage report: build-coverage/coverage-report/index.html"

# pre-commit: auto-format, then lint. Idempotent.
pre-commit: format lint

# install-hooks: drop a .git/hooks/pre-commit shim that runs `make lint`
# on every `git commit`. One-shot operator setup; idempotent.
install-hooks:
	@hook="$$(git rev-parse --git-path hooks)/pre-commit"; \
	if [ -f "$$hook" ]; then \
        case "$$(cat "$$hook")" in \
            "$$(printf '#!/bin/sh\nexec make lint')"|"$$(printf '#!/bin/sh\nexec make pre-commit')") ;; \
            *) echo "$$hook already exists; not replacing it"; exit 1 ;; \
        esac; \
    fi; \
	mkdir -p "$$(dirname "$$hook")" && printf '#!/bin/sh\nexec make lint\n' > "$$hook" && \
	chmod +x "$$hook" && echo "Installed $$hook (runs make lint)"

# Clean build artifacts
clean:
	@rm -rf $(BUILD_DIR) build-debug build-coverage build-bench build-fuzz build-asan build-tsan build-tidy docs/html
	@echo "Cleaned build directories"

# Run examples — each fetches a real public GRIB sidecar + one byte-range record.
run-nomads-idx: build
	@./$(BUILD_DIR)/examples/example_nomads_idx

run-ecmwf-index: build
	@./$(BUILD_DIR)/examples/example_ecmwf_index

# Help
help:
	@echo "grib-cpp Build System"
	@echo ""
	@echo "Targets:"
	@echo "  make build           - Configure and build the SDK (Release)"
	@echo "  make debug           - Configure and build the SDK (Debug)"
	@echo "  make test            - Run tests"
	@echo "  make lint            - Check code formatting + cpp_auto_audit"
	@echo "  make format          - Format code in place"
	@echo "  make tidy            - Run clang-tidy on SDK sources and examples"
	@echo "  make docs            - Build Doxygen API documentation"
	@echo "  make bench           - Build and dry-run benchmarks"
	@echo "  make consumers       - Verify relocated install and FetchContent consumers"
	@echo "  make coverage        - Generate code coverage report (requires lcov)"
	@echo "  make clean           - Remove build artifacts"
	@echo "  make help            - Show this help"
	@echo ""
	@echo "Examples:"
	@echo "  make run-nomads-idx  - Fetch a NOMADS .idx + one byte-range record"
	@echo "  make run-ecmwf-index - Fetch an ECMWF .index + one byte-range record"

# Markdown linting
lint-md:
	npx --yes markdownlint-cli2 "**/*.md"

format-md:
	npx --yes markdownlint-cli2 --fix "**/*.md"

consumers:
	@bash tools/test_consumers.sh $(CMAKE_ARGS)
