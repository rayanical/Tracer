<div align="center">

<h1>
  <img src="assets/tracer-wordmark.svg" alt="Tracer" width="400" />
</h1>

**Apple Preview for datasets — a native, local-first data explorer built in Blood, Metal, and embedded DuckDB.**

Drop any CSV, TSV, Excel, JSON, or Parquet file and understand it in seconds. Zero Electron, zero WebView, zero local web servers: a **3.6 MB native binary** (`21 MB` standalone macOS `.dmg` including DuckDB v1.5.6) with **71.8 ms cold Metal startup**, **~125 FPS custom shaders**, and **6.35 ms 1M-row table jumps**.

[Features](#what-it-does) · [Screenshots](#screenshots) · [Benchmarks](#benchmarked-performance) · [Engineering](#engineering-highlights) · [Development](DEVELOPMENT.md)

<br />

<img src="assets/screenshots/explore-dark.png" alt="Tracer — Obsidian & Red Chrome native workspace" width="100%" />

</div>

---

## What It Does

Tracer is built around one job: **open any dataset and understand it in seconds**, without setting up notebooks, servers, or heavyweight BI tools.

- **Instant Auto-Overview & Dataset Brief:** Drop or open a **CSV, TSV, `.xlsx`, JSON/NDJSON, or Parquet** file. Tracer profiles every column in embedded DuckDB, selects the highest-signal lead visualization, computes 4 reactive executive KPIs, and asynchronously generates a concise 2-sentence **`gpt-6-luna` Dataset Brief** that auto-tucks cleanly into the header `ⓘ` button.
- **One Command Bar (`⌘K` or `/`), Two Intelligence Paths:**
  - *Visual edits & filtering* (`compare wealth across regions over time`, `exclude Africa`, `top 5`, `show table`, `clear filters`) route through **Google Gemini Decisions 2** (`gemini-decision-2`, **172 ms** median) or the **0.07 ms** offline deterministic parser directly into DuckDB—mutating the live chart in place with instant `⌘Z` undo.
  - *Analytical questions* (`what is this dataset about?`, `why does Oceania lead?`, `any data quality risks?`) route to **`gpt-6-luna`** (`/v1/responses`, `reasoning.effort: "medium"`) grounded strictly in computed DuckDB values, KPIs, and active filters—appearing in a frosted Answer Card with 1-click **`Visualize →`** actions and full-session context.
- **Direct Manipulation & Source-Row Drilldown:** Click the chart title for progressive-disclosure controls (Line, Bar, Area, Pie, Scatter, Histogram, aggregation, axes, Compare By, Sort, Top-N). Hover any datum for anchored tooltips, or click a point to filter, exclude, or open a virtualized drawer of the exact matching source rows.
- **1M+ Row Virtualized Table (`⌘2`):** Browse and sort million-row datasets effortlessly with click-to-sort column headers, semantic type tags, and instant keyset paging.
- **Multi-Dataset Vertical Tabs (`⌘\`):** Open or drag-and-drop multiple files side by side with independent filters, undo stacks, and conversation histories.
- **Local-First & Offline-Capable:** Every chart, filter, sort, profile, and export (`SVG`, `PNG`, `CSV`) runs locally in DuckDB with zero network calls. AI is optional bring-your-own-key stored in macOS Keychain (`⌘,`), with `store: false` and schema-only transmission by default.

## Screenshots

<p align="center">
  <img src="assets/screenshots/bar-dark.png" alt="Sculpted Red Chrome Bar Chart & Reactive KPIs" width="49%" />
  <img src="assets/screenshots/popover-dark.png" alt="Frosted Liquid-Glass Chart Controls" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/table-dark.png" alt="Virtualized 1M+ Row Table" width="49%" />
  <img src="assets/screenshots/drilldown-dark.png" alt="Source-Row Drilldown Drawer" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/explore-light.png" alt="Light Theme" width="49%" />
  <img src="assets/screenshots/settings-dark.png" alt="Dual-Key Settings & Privacy Controls" width="49%" />
</p>

## Benchmarked Performance

Measured on Apple Silicon macOS (arm64, 8 cores, 16 GiB RAM) with `--opt 3` release builds across 5 isolated runs per workload and verified numerical parity (`parity=True` across all datasets).

### Legacy Web Stack vs. Tracer Native

Replacing the legacy Python + FastAPI + Next.js + browser architecture with native Blood, Metal, and C-API DuckDB bindings delivered order-of-magnitude gains across startup, memory, and ingestion:

| Workload | Legacy (Python + Next.js) | Tracer Native (`--opt 3`) | Speedup | RAM Reduction |
| --- | ---: | ---: | ---: | ---: |
| **Cold Engine Startup + DuckDB Init** | `671.23 ms` (`133.1 MiB`) | **`5.71 ms`** (`24.3 MiB`) | **117.6x** | **-81.8%** |
| **Gapminder Ingest + Profile (1.7k × 6)** | `158.93 ms` (`167.3 MiB`) | **`14.47 ms`** (`43.3 MiB`) | **10.98x** | **-74.1%** |
| **Small 10k × 5 Ingest + Profile** | `192.95 ms` (`168.6 MiB`) | **`26.71 ms`** (`44.9 MiB`) | **7.22x** | **-73.4%** |
| **Wide 10k × 50 Columns Ingest** | `494.07 ms` (`204.7 MiB`) | **`183.12 ms`** (`106.3 MiB`) | **2.70x** | **-48.1%** |
| **Million-Row Ingest (1M × 5)** | `1,788.35 ms` (`263.0 MiB`) | **`515.29 ms`** (`237.4 MiB`) | **3.47x** | **-9.7%** |
| **Warm Repeated Aggregation (1M rows)** | `0.036 ms` | **`0.003 ms`** | **12.0x** | — |

### Live Desktop & AI Responsiveness (`./dist/tracer --profile`)

| Interactive Metric | Measured (`--opt 3`) | Notes |
| --- | ---: | --- |
| **Native Binary / DMG Footprint** | **3.6 MB** (`21 MB` DMG) | Self-contained `Tracer.app` (`58 MB` incl. arm64 DuckDB v1.5.6) |
| **Cold Metal First Frame + Custom Shaders** | **71.77 ms** · `66.7 MiB` RSS | CoreText + `5.71 ms` live MSL shader load + Metal present |
| **Animated Chart Morph (10 frames)** | **8.00 ms / frame** (~125 FPS) | Zero-bounce `ui.motion` transitions + live Metal shaders |
| **Drop-to-First-Insight (Gapminder)** | **20.49 ms** | `12.9 ms` import · `0.51 ms` overview · `5.8 ms` Metal |
| **Chart Switch / Filter Toggle (100k rows)** | **6.21 ms** / **10.72 ms** | Version-keyed cache + GPU layout + Metal present |
| **1M-Row `ui.VList` Jump to Row 500,000** | **6.35 ms** | **11.15x faster** than `OFFSET` paging (`70.96 ms` → `6.35 ms`) |
| **Hover Redraw Deduplication** | **1 / 100 events** | Quantized pointer cells; **0% idle GPU** when cursor stops |
| **Live AI Routing (`gemini-decision-2`)** | **172 ms** median (**93.8%** eval) | 15/16 strict pass rate & 6/6 multi-turn coherence across 4 datasets |
| **Live Dataset Brief (`gpt-6-luna`)** | **603 ms** (`effort: "none"`) | Non-blocking background summary (`store: false`) |
| **Live Grounded Q&A (`gpt-6-luna`)** | **1,684 ms** (`effort: "medium"`) | Exact DuckDB-grounded answers, zero hallucination |

Full methodology, raw JSON outputs, and limiter analysis: [benchmarks/BENCHMARKS.md](benchmarks/BENCHMARKS.md).

## Engineering Highlights

- **Native Systems Stack (Zero JS / Zero Python):** Written in Anomaly's **Blood** (`v0.0.19`) with compile-time linear ownership for C handles, explicit typed effects (`needs { duckdb.Native, net_curl.HttpClient, ui.desktop.CredentialHost }`), and direct **DuckDB v1.5.6** C DataChunk FFI ([pkg/duckdb/](pkg/duckdb)).
- **Localized Custom Metal Shaders & Raycast-Crisp Motion:** Five custom MSL fragment shader materials (`ObsidianChartPanel`, `RedChromeEdgeCard`, `BlackChromeSurface`, `RubyChromeButton`, `SculptedRedChromeBar`) plus localized 3-tap RGB chromatic rim refraction in `fs_frosted` ([apps/tracer/shaders.blood](apps/tracer/shaders.blood)), compiled live at startup (`5.7 ms`). Driven by Blood UI's zero-bounce `ui.motion` (`95–130 ms` transitions, full-geometry chart cross-fades, cursor-only specular lighting that sleeps at 0% idle GPU).
- **Zero-Regex Batched Type Probing & Streaming Profiling:** Profiling revealed RE2 regex evaluation dominated ingestion (>70%). Replacing per-column regexes with a batched 16-column `TRY_CAST` + byte-prefix fast path and lazy peek cut wide-table ingest by **3.0–3.6x**, paired with `pkg/csv` SIMD scanning, pure-Blood `.xlsx` parsing (`pkg/zip` + `pkg/xml`), and `pkg/sketch` KLL quantile sketches for single-pass IQR outlier detection.
- **Lock-Free Dual Workers & Keyset Virtualization:** Dedicated DuckDB and HTTPS background worker channels ensure 1M-row imports and API calls never block the Metal render loop. Virtualized tables use Blood UI's Fenwick-tree `ui.VList` backed by `_row_ordinal` keyset paging and outer-subquery casting, cutting 1M-row random jumps from `70.96 ms` to **`6.35 ms`**.
- **Hybrid Dual-Model AI & Security Hardening:** Fast constrained classification via **Gemini Decisions 2** paired with a native-Blood full-session `ConversationContext` (verbatim history up to 12k tokens + rolling compaction) over OpenAI `/v1/responses` (`gpt-6-luna`, `store: false`). All outbound HTTPS links audited OS **libcurl** (TLS 1.2+, strict certificate/host checks, disabled redirects, CRLF header rejection), keys live exclusively in macOS Keychain, and CSV exports neutralize formula injection and validate canonical overwrite paths.

### Workspace Architecture

```text
workspace.blood
├── pkg/duckdb/       Native DuckDB v1.5.6 C DataChunk API bindings (linear handles, zero leaks)
├── pkg/net_curl/     Audited OS libcurl TLS 1.2+ HTTPS transport with latency telemetry & CRLF guards
├── pkg/macos_drop/   Native macOS NSDraggingDestination & Finder "Open With" shim with pipe wakeup
├── pkg/engine/       CSV/TSV/XLSX/JSON/Parquet ingest, KLL outliers, reactive KPIs, keyset VList paging
├── pkg/ai/           Offline parser, Gemini Decisions 2 router, gpt-6-luna brief/Q&A & ConversationContext
├── pkg/viz/          Obsidian/Red Chrome palette, Heckbert ticks, shared Pie/Scatter layout, SVG/PNG/CSV export
└── apps/tracer/      Native Blood UI Metal app (custom MSL shaders, ui.motion, dual workers, Keychain BYOK)
```

## Keyboard Shortcuts

`⌘O` Open dataset · `⌘1` / `⌘2` Chart / Table · `/` or `⌘K` Command bar · `⌘\` Toggle sidebar · `⌘Z` / `⇧⌘Z` Undo / Redo · `⌘,` Settings · `Esc` Dismiss

---

Looking to build from source, run the 51 native tests, reproduce the benchmarks, or package a macOS `.dmg`? See **[DEVELOPMENT.md](DEVELOPMENT.md)**.
