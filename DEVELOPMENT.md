# Developing Tracer

Local setup, test commands, profiling, benchmarking, and native packaging instructions for Tracer.

## Prerequisites

- **macOS (Apple Silicon / arm64):** Xcode Command Line Tools 16.3+ and Blood `v0.0.19+`.
- **Linux (x86_64):** Clang 19+ and Vulkan / Wayland / XCB / FreeType / HarfBuzz / Fontconfig development headers.

## Setup

```sh
# 1. Install the Blood toolchain
curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh && sh install.sh
export PATH="$HOME/.blood/bin:$PATH"

# 2. Fetch the native DuckDB v1.5.6 C library (into third_party/duckdb/)
sh scripts/fetch-duckdb.sh

# 3. Verify package lock and workspace typecheck
blood pkg lock
blood check --all-errors
```

## Running & Testing

```sh
# Run the full native test suite (51 tests across all 7 workspace packages)
blood test --engine native

# Verify all C11 FFI shims compile cleanly with strict warnings
cc -std=c11 -Wall -Wextra -Werror -c pkg/net_curl/curl_shim.c -o /tmp/curl_shim.o && rm -f /tmp/curl_shim.o

# Build optimized native binary and launch with the bundled Gapminder dataset
blood build tracer.main --opt 3 -o dist/tracer
./dist/tracer --open assets/datasets/gapminder.csv
```

## Profiling, Screenshots & Benchmarks

```sh
# Run live Metal + DuckDB + VList interactive profiler (1.7k -> 1M rows)
./dist/tracer --profile

# Render headless Retina screenshots across all views (dark & light)
./dist/tracer --screenshot /tmp/tracer-shots

# Headless engine startup & ingestion micro-benchmarks
./dist/tracer --bench-startup
./dist/tracer --bench assets/datasets/gapminder.csv gapminder
```

See [benchmarks/BENCHMARKS.md](benchmarks/BENCHMARKS.md) for the full pre- vs. post-refactor comparison and raw JSON outputs.

## Packaging Standalone Installers

```sh
# macOS standalone Tracer.app bundle + compressed DMG (dist/Tracer-2.0.0-macos-arm64.dmg)
sh scripts/bundle-macos.sh

# Linux AppDir / tarball packaging
sh scripts/bundle-linux.sh
```

## Local Data & Keychain Storage

- **Preferences:** `~/.tracer/prefs.json` (theme, onboarding status, `auto_brief` toggle).
- **DuckDB spill directory:** `~/.tracer/spill/` (used automatically for large out-of-core sorts/aggregations).
- **API keys:** Stored strictly in macOS Keychain under service `com.tracer.analytics` (accounts `gemini_api_key` and `openai_api_key`) — never written to disk or repo files.
