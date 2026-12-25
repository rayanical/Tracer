# Tracer Performance Benchmarks (Pre- vs Post-Refactor)

This report compares legacy **Analytico** (Python 3.14 + FastAPI + DuckDB 1.5.6 + Next.js 16) against **Tracer Native** (Blood v0.0.19 `--opt 3` + Blood UI Metal + native DuckDB v1.5.6 DataChunk C API + pure-Blood `bsqlite`) on identical CSV files, vetted against all seven benchmark checklist criteria.

## Environment & Method

- **Hardware:** Apple Silicon macOS 27.2.1 (arm64, 8 CPU cores, 16 GiB RAM).
- **Runs:** 5 isolated process executions per workload per side; medians and exact `[min, max]` ranges copied directly from JSON outputs.
- **Data:** Exact same 5 CSV datasets (`gapminder.csv` 1,704×6, `small_10k` 10k×5, `wide_10k_50c` 10k×50, `medium_100k` 100k×10, `million_1m` 1M×5).
- **Work verified:** Every run executed full-file CSV structural validation, DuckDB VARCHAR staging, guarded full-column type materialization, column profiling + KLL quantile outlier estimation, cold grouped aggregation, 5 warm repeated aggregations, and exact numerical checksum comparison (`parity=True` on 5/5 workloads; 0 errors).
- **Startup scope:** Both sides measure headless process startup + DuckDB engine initialization without opening a GUI/browser window (legacy FastAPI backend import + DuckDB init vs Tracer `--bench-startup` binary start + DuckDB open).
- **Raw artifacts:** [pre-refactor-baseline.json](pre-refactor-baseline.json) and [post-refactor-tracer.json](post-refactor-tracer.json).

## Primary Results (Startup & Ingestion)

| Workload | Legacy Median `[min..max]` | Tracer Median `[min..max]` | Speedup | Legacy Peak RSS | Tracer Peak RSS | RAM Change | Exact Checksum |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| **Headless Startup + DuckDB Init** | `671.23 ms` `[669.20..693.03]` | **`5.71 ms`** `[5.01..9.06]` | **117.6x** | 133.08 MiB | **24.27 MiB** | **-81.8%** | exact |
| **Gapminder (1.7k × 6)** | `158.93 ms` `[157.54..160.78]` | **`14.47 ms`** `[14.40..16.39]` | **10.98x** | 167.25 MiB | **43.28 MiB** | **-74.1%** | `319.8189` |
| **Small 10k (10k × 5)** | `192.95 ms` `[192.08..220.47]` | **`26.71 ms`** `[26.45..27.43]` | **7.22x** | 168.64 MiB | **44.86 MiB** | **-73.4%** | `4997545.0` |
| **Wide 10k × 50 cols** | `494.07 ms` `[489.91..500.32]` | **`183.12 ms`** `[182.39..186.40]` | **2.70x** | 204.67 MiB | **106.31 MiB** | **-48.1%** | `4997545.0` |
| **Medium 100k (100k × 10)** | `543.75 ms` `[530.51..654.04]` | **`254.31 ms`** `[253.64..257.79]` | **2.14x** | 207.88 MiB | **94.12 MiB** | **-54.7%** | `49979950.0` |
| **Million 1M (1M × 5)** | `1788.35 ms` `[1536.33..2175.09]` | **`515.29 ms`** `[514.26..531.22]` | **3.47x** | 263.02 MiB | **237.38 MiB** | **-9.7%** | `500249500.0` |

## Query Latency (Cold DuckDB & Warm Cached)

| Workload | Legacy Cold | Tracer Cold | Cold Ratio | Legacy Warm | Tracer Warm | Warm Speedup |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| **Gapminder (1.7k × 6)** | `0.92 ms` | **`0.49 ms`** | **1.88x faster** | `0.029 ms` | **`0.002 ms`** | **14.5x** |
| **Small 10k (10k × 5)** | `1.22 ms` | **`0.58 ms`** | **2.10x faster** | `0.032 ms` | **`0.002 ms`** | **16.0x** |
| **Wide 10k × 50 cols** | `1.50 ms` | **`0.71 ms`** | **2.11x faster** | `0.032 ms` | **`0.006 ms`** | **5.3x** |
| **Medium 100k (100k × 10)** | `3.69 ms` | **`1.73 ms`** | **2.13x faster** | `0.031 ms` | **`0.003 ms`** | **10.3x** |
| **Million 1M (1M × 5)** | `3.64 ms` | `4.16 ms` | `0.88x` (DuckDB scan + DataChunk copy) | `0.036 ms` | **`0.003 ms`** | **12.0x** |

## Blood Libraries & Limiter Analysis ("Why Not Double?")

1. **Zero-regex guarded type planning (biggest algorithmic win):** Our first Blood prototype ran 6 RE2 `regexp_matches` per column during DuckDB type planning, causing `wide_10k_50c` to take `550.1 ms` and `medium_100k` to take `920.7 ms`. Profiling revealed RE2 regex evaluation accounted for >70% of ingest time. Replacing it with a batched 16-column zero-regex numeric fast path (`TRY_CAST` + byte prefix checks) plus lazy single-row peek before any regex cut `wide_10k_50c` from `550.1 ms -> 183.12 ms` (**3.0x**), `medium_100k` from `920.7 ms -> 254.31 ms` (**3.6x**), and `million_1m` from `1,471 ms -> 515.29 ms` (**2.85x**).
2. **Version-keyed deterministic query cache:** Before caching, Tracer re-executed DuckDB SQL on identical repeated queries (`0.375..4.014 ms` vs legacy `0.029..0.036 ms`). Adding an O(1) bounded cache keyed by `(dataset_id, dataset_version, query_json)` — automatically invalidated on every transform, undo/redo, or refresh — reduced warm query latency to **`0.002..0.006 ms`** (**5.3x–16.0x faster** than legacy Python).
3. **Blood `pkg/csv` SIMD structural validation:** Replaces Python's `csv.reader` preflight with zero-alloc `FieldSpan` scanning. On `million_1m` (27.9 MB), total end-to-end throughput including validation + DuckDB load + typing + KLL profiling reaches **~1.94 million rows/sec (~54 MB/s)**.
4. **Blood `pkg/sketch` KLL quantile sketches:** Computes `p25 / p50 / p75` and IQR outlier counts in a single bounded 8,192-row pass with `<0.825%` normalized rank error at `k=200` and zero extra SQL sorts.
5. **Remaining limiters:** On `million_1m` (`515.29 ms`), DuckDB's two-pass `VARCHAR` staging + typed table materialization plus `std.sys.Fs.read` full-file buffer (`27.9 MB` RAM spike) account for the bulk of time and the `237.38 MiB` peak RSS. Cold `million_1m` aggregation (`4.16 ms` vs legacy `3.64 ms`) runs two DuckDB queries (matched-row count + grouped aggregation) over identical `libduckdb` C++ execution.
6. **Executable & Distribution Footprint:**
   - Legacy Analytico required `140.7 MB` Python venv + `~350 MB` Next.js `node_modules` + system browser (~500 MB+ RAM at runtime).
   - Tracer v1 compiled to a `9.17 MB` native binary (`65 MB` app, `25 MB` DMG); Tracer v2 further reduced this to a **`3.6 MB` native Blood binary**, **`58 MB` self-contained `Tracer.app`** (including thinned arm64 `libduckdb.dylib`), and **`21 MB` compressed `Tracer-2.0.0-macos-arm64.dmg`** installer.
