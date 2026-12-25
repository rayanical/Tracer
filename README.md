<div align="center">

<h1>
  <img src="assets/tracer-wordmark.svg" alt="Tracer" width="380" />
</h1>

A local-first desktop app for exploring CSV, TSV, Excel, JSON, and Parquet files. Written in Blood with Metal rendering and embedded DuckDB.

Compiles to a 3.6 MB native binary (21 MB macOS DMG including DuckDB v1.5.6) with 71.8 ms cold window startup, 125 FPS Metal charts, and 6.35 ms jumps across million-row tables.

**[Download for macOS (Apple Silicon)](https://github.com/rayanical/Tracer/releases/latest/download/Tracer-2.0.0-macos-arm64.dmg)** · [All Releases](https://github.com/rayanical/Tracer/releases)

<sub>Ad-hoc signed build: after dragging `Tracer.app` to Applications, run `xattr -cr /Applications/Tracer.app` once before first launch.</sub>

[Demo](#demo) · [Features](#features) · [Screenshots](#screenshots) · [Benchmarks](#benchmarks) · [Architecture](#architecture) · [Development](DEVELOPMENT.md)

</div>

## Demo

https://github.com/user-attachments/assets/69fd0435-eeb9-4caa-b3d3-80c8041eaaa9

## Features

- **Instant overview and dataset brief.** Drop or open a CSV, TSV, `.xlsx`, JSON, NDJSON, or Parquet file. Tracer profiles every column in embedded DuckDB, picks a default chart, computes four reactive summary metrics, and writes a two-sentence brief via `gpt-6-luna` that tucks into the header `ⓘ` button.
- **Natural language for both charts and questions.** Press `⌘K` or `/` to type against the active dataset. Visualization, filter, sort, comparison, and table commands route through Google Gemini Decisions 2 (`gemini-decision-2`, 172 ms median) or the 0.07 ms offline parser directly to DuckDB. Open questions route to `gpt-6-luna` (`/v1/responses`, medium reasoning) grounded in the active chart's computed values, filters, and statistics, with one-click follow-up actions to update the chart.
- **Direct chart controls and source rows.** Click the chart title to change chart type (Line, Bar, Area, Pie, Scatter, Histogram), aggregation, axes, comparison series, sort order, or Top-N limit. Click any bar or point to filter, exclude, or open a virtualized drawer of matching source rows.
- **Million-row table view.** Press `⌘2` for a virtualized table with click-to-sort columns, inferred type labels, and keyset paging over DuckDB.
- **Multiple open datasets.** Open or drop multiple files into the left sidebar (`⌘\`). Each tab keeps its own filters, undo history, and conversation context.
- **Local by default.** Charts, filters, sorting, profiling, and exports (SVG, PNG, CSV) run locally with no network access. AI is optional bring-your-own-key stored in macOS Keychain (`⌘,`), sent with `store: false` and schema metadata only unless sample values are enabled.

## Screenshots

<p align="center">
  <img src="assets/screenshots/bar-dark.png" alt="Bar chart and reactive summary metrics" width="49%" />
  <img src="assets/screenshots/popover-dark.png" alt="Chart controls popover" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/table-dark.png" alt="Virtualized table view" width="49%" />
  <img src="assets/screenshots/drilldown-dark.png" alt="Source-row drilldown drawer" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/explore-light.png" alt="Light theme" width="49%" />
  <img src="assets/screenshots/settings-dark.png" alt="Settings and Keychain BYOK" width="49%" />
</p>

## Benchmarks

Measured on Apple Silicon macOS (arm64, 8 cores, 16 GiB RAM) with `--opt 3` release builds across five isolated runs per workload and verified numerical parity across all datasets.

### Legacy Python + Next.js stack vs. Tracer native

| Workload | Legacy stack | Tracer native (`--opt 3`) | Speedup | Peak RAM change |
| --- | ---: | ---: | ---: | ---: |
| Cold engine startup and DuckDB init | `671.23 ms` (`133.1 MiB`) | **`5.71 ms`** (`24.3 MiB`) | **117.6x** | **-81.8%** |
| Gapminder ingest and profile (1.7k x 6) | `158.93 ms` (`167.3 MiB`) | **`14.47 ms`** (`43.3 MiB`) | **10.98x** | **-74.1%** |
| Small CSV ingest and profile (10k x 5) | `192.95 ms` (`168.6 MiB`) | **`26.71 ms`** (`44.9 MiB`) | **7.22x** | **-73.4%** |
| Wide CSV ingest (10k x 50 columns) | `494.07 ms` (`204.7 MiB`) | **`183.12 ms`** (`106.3 MiB`) | **2.70x** | **-48.1%** |
| Million-row CSV ingest (1M x 5) | `1,788.35 ms` (`263.0 MiB`) | **`515.29 ms`** (`237.4 MiB`) | **3.47x** | **-9.7%** |
| Warm repeated aggregation (1M rows) | `0.036 ms` | **`0.003 ms`** | **12.0x** | |

### Live Metal UI and AI latency (`./dist/tracer --profile`)

| Metric | Measured | Details |
| --- | ---: | --- |
| Binary and installer size | **3.6 MB** (`21 MB` DMG) | Self-contained `Tracer.app` (58 MB including arm64 DuckDB v1.5.6) |
| Cold Metal first frame and shaders | **71.77 ms** (`66.7 MiB` RSS) | CoreText init, 5.71 ms MSL shader compile, Metal present |
| Animated chart transition (10 frames) | **8.00 ms / frame** (~125 FPS) | `ui.motion` zero-bounce transitions with custom Metal shaders |
| Drop to first rendered chart (Gapminder) | **20.49 ms** | 12.9 ms import, 0.51 ms overview, 5.8 ms Metal |
| Chart switch and filter toggle (100k rows) | **6.21 ms** / **10.72 ms** | Version-keyed cache and Metal render |
| 1M-row virtualized table jump to row 500k | **6.35 ms** | 11.15x faster than `OFFSET` paging (`70.96 ms` before) |
| Idle GPU and hover deduplication | **0% idle** / **1 of 100 events** | Cursor-only specular lighting; quantized hover cells |
| Live Gemini Decisions 2 routing | **172 ms** median | 15/16 strict pass rate and 6/6 multi-turn coherence across 4 datasets |
| Live `gpt-6-luna` dataset brief | **603 ms** | Runs in background (`reasoning.effort: "none"`, `store: false`) |
| Live `gpt-6-luna` grounded Q&A | **1,684 ms** | Uses `reasoning.effort: "medium"` grounded in computed DuckDB rows |

Raw JSON benchmark artifacts and limiter analysis live in [benchmarks/BENCHMARKS.md](benchmarks/BENCHMARKS.md).

## Architecture

- **Native Blood and DuckDB C API.** Written in Blood (`v0.0.19`) with compile-time linear ownership for DuckDB C DataChunk handles and typed effects (`needs { duckdb.Native, net_curl.HttpClient, ui.desktop.CredentialHost }`), with no Electron, WebView, Node, or Python runtime.
- **Custom Metal shaders.** Five localized MSL fragment materials (`ObsidianChartPanel`, `RedChromeEdgeCard`, `BlackChromeSurface`, `RubyChromeButton`, `SculptedRedChromeBar`) and 3-tap RGB rim refraction in `fs_frosted` compile at startup in 5.7 ms. Specular lighting tracks the cursor and sleeps at 0% GPU at rest.
- **Fast ingestion and profiling.** A batched 16-column `TRY_CAST` and byte-prefix type probe replaced per-column RE2 regex checks, cutting wide-table ingestion by 3.0 to 3.6x. CSV validation uses `pkg/csv` SIMD spans, Excel parsing uses pure-Blood `pkg/zip` and `pkg/xml`, and IQR outlier counts use `pkg/sketch` KLL quantile sketches.
- **Non-blocking workers and keyset paging.** Separate DuckDB and HTTPS worker channels keep the Metal render loop off I/O and SQL work. The virtualized `ui.VList` table pages via `_row_ordinal` keysets and casts only visible rows, dropping 1M-row random jumps from 70.96 ms to 6.35 ms.
- **Dual-model AI and security.** Constrained view updates use Google Gemini Decisions 2 while free-form dataset briefs and questions use OpenAI `gpt-6-luna` over `/v1/responses` (`store: false`) with a token-budgeted `ConversationContext` (verbatim history up to 12k tokens with rolling compaction). HTTPS calls link audited OS `libcurl` (TLS 1.2+, strict certificate checks, no redirects, CRLF header rejection), API keys live in macOS Keychain, and CSV exports neutralize formula prefixes.

```text
workspace.blood
├── pkg/duckdb/       Native DuckDB v1.5.6 C DataChunk bindings
├── pkg/net_curl/     Audited OS libcurl TLS 1.2+ HTTPS client with latency reporting
├── pkg/macos_drop/   Native macOS drag-and-drop and Finder "Open With" shim
├── pkg/engine/       CSV/TSV/XLSX/JSON/Parquet ingest, KLL outliers, reactive KPIs, keyset paging
├── pkg/ai/           Offline parser, Gemini Decisions 2 router, gpt-6-luna brief/Q&A, ConversationContext
├── pkg/viz/          Dark/light palettes, Heckbert ticks, Pie/Scatter geometry, SVG/PNG/CSV export
└── apps/tracer/      Blood UI Metal desktop app, MSL shaders, ui.motion, dual workers, Keychain BYOK
```

## Keyboard shortcuts

`⌘O` Open dataset · `⌘1` / `⌘2` Chart / Table · `/` or `⌘K` Command bar · `⌘\` Toggle sidebar · `⌘Z` / `⇧⌘Z` Undo / Redo · `⌘,` Settings · `Esc` Dismiss

For local build setup, running the 51 native tests, reproducing benchmarks, and packaging macOS or Linux builds, see [DEVELOPMENT.md](DEVELOPMENT.md).
