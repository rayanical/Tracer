<div align="center">

<h1>
  <img src="assets/tracer-wordmark.svg" alt="Tracer" width="460" />
</h1>

**Local-first, GPU-accelerated, AI-native desktop analytics built in Blood, Blood UI, and native DuckDB.**

Zero Electron. Zero WebView. Zero Next.js. Zero FastAPI. Zero local web servers. Compiles to a **9.2 MB native binary** (`25 MB` standalone macOS `.dmg` including DuckDB v1.5.6 and embedded SQLite) with **5.71 ms headless engine startup**.

[Workspace](#workspace) · [Benchmarks](#benchmarks) · [Architecture](#architecture) · [Build & Run](#build-and-run)

</div>

## Workspace

Open a file or choose **Open sample data**. Start a new analysis from the sidebar. Ask a question with Enter or ⌘Enter. Use **Edit, filter & export** for manual controls, **Analyze** for statistics and **Data table** to inspect or clean records. Click a chart point for source rows. **Insights** describes the full dataset.

Try this sequence with Gapminder.

1. Ask “average life_exp by continent”.
2. Apply `continent = Europe` in the filter field.
3. Ask “break that down by year”, then “forecast the next 3 periods”.
4. Ask “put everything into a dashboard”. Reopen the analysis from the sidebar.

Use ⌘Z and ⇧⌘Z for workspace changes, and ⌘K for commands. Undo history lasts for the session. Saved analyses restore their conversation, latest chart, filters, transformation steps, notebook and dashboard from SQLite. Keep the original files available. Joined and appended datasets must be recreated after restart.

Offline commands include `exclude Europe`, `filter year >= 1990`, `create column double_pop = pop * 2`, `remove duplicates`, `join customers.csv on customer_id`, `append orders.csv`, `run linear regression`, `pin this chart` and `export this as PDF`. Exports open a native save dialog. Forecasts use ordered observations from the visible chart, so one period means one chart interval.

## What Tracer Does

- **Multi-format local data engine:** Import **CSV, TSV, Excel (`.xlsx`), JSON/NDJSON, and Parquet** simultaneously into an embedded native DuckDB v1.5.6 engine. Supports multi-dataset `JOIN` and `UNION`, calculated columns, reversible cleaning (drop duplicates, drop nulls, trim, undo/redo replayed from immutable source tables), guarded type inference, KLL quantile outlier detection (`pkg/sketch`), and persistent local workspace storage (`pkg/sql` + `pkg/bsqlite`).
- **GPU-accelerated Blood UI:** Native Metal (macOS) and Vulkan/wgpu (Linux) rendering with neutral dark and light themes with vermilion accents, `⌘K` fuzzy Command Palette (`pkg/fuzzy`), interactive hover tooltips, click-to-drill-down source row inspection, virtualized/bounded table paging, and native OS file dialogs (`ui.desktop`).
- **AI-native analytics (optional, offline-first):**
  - **OpenAI Decisions API (`/v1/decisions`, `gpt-6-luna`)** for fast constrained intent routing, column selection, chart selection, aggregation, and tool selection (`$0.10/1M` input, `$0.00` output).
  - **OpenAI Responses API (`/v1/responses`, `gpt-6-luna` / `gpt-6-sol` / `gpt-6-astra`)** with `store: false` enforced on every call as a fallback for structured chart planning.
  - All numbers are computed deterministically by DuckDB; AI never fabricates numerical results. Manual controls and supported local commands work offline. With OpenAI enabled, online planning can send schema statistics, chart settings, your question and recent online prompts. Sample values are off by default.
- **Agentic Experiments & Sandboxed Execution:**
  - Native pure-Blood statistical suite (zero Python required): **Welch's t-test**, **OLS linear regression**, multi-threaded SIMD **k-means++ clustering (`pkg/kmeans`)**, **Holt linear forecasting** with 95% intervals, and seeded **Monte Carlo bootstrap simulation**.
  - Strictly isolated **macOS Seatbelt (`sandbox-exec`) Python runner**: `(deny network*)`, writes confined to isolated temp scratch, reads restricted to Python runtime and read-only exported dataset CSV (no `~/.ssh`, `~/.aws`, or `/Users` read access), stripped environment secrets, and `RLIMIT_CPU` / `RLIMIT_FSIZE` limits.
- **Native Exports:** Crisp vector **SVG**, **PNG** (`pkg/image`), multi-page vector **PDF 1.4**, and **CSV** (`pkg/csv`) with zero browser dependencies.
- **Privacy & Audited Security:** Bring-your-own-key stored strictly in macOS **Security.framework Keychain** (`ui.desktop.CredentialHost`), audited OS **`libcurl`** TLS 1.2+ (never Blood's unaudited `pkg/tls`), and an in-app **Outbound AI Payload Audit Log**.

## Benchmarks

Measured on Apple Silicon macOS (8 cores, 16 GB RAM), 5 runs per workload on identical CSV files with release `--opt 3` builds and verified exact numerical checksum parity. Full vetted report in [benchmarks/BENCHMARKS.md](benchmarks/BENCHMARKS.md).

| Metric / Workload | Legacy Analytico (Python + FastAPI + DuckDB) | **Tracer Native (Blood + Blood UI + DuckDB)** | Delta | Parity |
| --- | ---: | ---: | ---: | :---: |
| **Headless Startup + DuckDB** | 671.23 ms · 133.1 MiB | **5.71 ms · 24.3 MiB** | **117.6x faster · -81.8% RAM** | exact |
| **Executable / Runtime** | 140.7 MB venv (+ ~350 MB Next.js) | **9.2 MB binary (`25 MB` DMG)** | **~95% smaller** | — |
| **Gapminder (1,704 × 6)** | 158.9 ms · 167.2 MiB | **14.5 ms · 43.3 MiB** | **10.98x faster · -74.1% RAM** | `319.8189` ✓ |
| **Small 10k (10,000 × 5)** | 192.9 ms · 168.6 MiB | **26.7 ms · 44.9 MiB** | **7.22x faster · -73.4% RAM** | `4997545.0` ✓ |
| **Wide 10k × 50 cols** | 494.1 ms · 204.7 MiB | **183.1 ms · 106.3 MiB** | **2.70x faster · -48.1% RAM** | `4997545.0` ✓ |
| **Medium 100k (100,000 × 10)** | 543.8 ms · 207.9 MiB | **254.3 ms · 94.1 MiB** | **2.14x faster · -54.7% RAM** | `49979950.0` ✓ |
| **Million 1M (1,000,000 × 5)** | 1,788.3 ms · 263.0 MiB | **515.3 ms · 237.4 MiB** | **3.47x faster · -9.7% RAM** | `500249500.0` ✓ |
| **Warm Cached Query (1M)** | 0.036 ms | **0.003 ms** | **12.0x faster** | exact |

## Architecture

```text
workspace.blood
├── pkg/duckdb/       Native DuckDB v1.5.6 C DataChunk API bindings (linear handles, zero leaks)
├── pkg/net_curl/     Audited OS libcurl TLS 1.2+ HTTPS client (never Blood's unaudited pkg/tls)
├── pkg/engine/       CSV/TSV (pkg/csv SIMD), XLSX (pkg/zip+pkg/xml), JSON, Parquet, KLL outliers (pkg/sketch), reversible transforms, joins/unions, deterministic aggregation, SQLite workspace (pkg/bsqlite)
├── pkg/ai/           OpenAI Decisions (gpt-6-luna) + Responses (store: false) + local offline planner & insights
├── pkg/sandbox/      Native Blood stats (Welch t-test, OLS, pkg/kmeans, Holt, Monte Carlo) + macOS Seatbelt Python sandbox
├── pkg/viz/          Shared GPU chart geometry, Blood crimson dark/light palette, dashboard grid, SVG/PNG/PDF 1.4 export
└── apps/tracer/      Native Blood UI desktop app (Metal/wgpu, ui.desktop Keychain + file dialogs, pkg/fuzzy Cmd+K palette)
```

## Build and Run

Requires Blood `v0.0.19+` and Xcode Command Line Tools 16.3+ (macOS Apple Silicon) or Clang 19 + Vulkan/Wayland/XCB/FreeType/HarfBuzz/Fontconfig dev packages (Linux).

```sh
# 1. Install Blood toolchain (if not installed)
curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh && sh install.sh
export PATH="$HOME/.blood/bin:$PATH"

# 2. Fetch native DuckDB v1.5.6 C library
sh scripts/fetch-duckdb.sh

# 3. Verify packages, typecheck, and run all native tests
blood pkg lock
blood check --all-errors
blood test --engine native

# 4. Build and launch Tracer
blood build tracer.main --opt 3 -o dist/tracer
./dist/tracer

# 5. Package standalone macOS Tracer.app and DMG installer
sh scripts/bundle-macos.sh
```
