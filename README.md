<div align="center">

<h1>
  <img src="assets/tracer-wordmark.svg" alt="Tracer" width="420" />
</h1>

**Apple Preview for datasets — a fast, native, local-first data explorer built in Blood, Blood UI, and embedded DuckDB.**

Zero Electron. Zero WebView. Zero local web servers. Compiles to a **3.4 MB native binary** (`21 MB` standalone macOS `.dmg` including DuckDB v1.5.6) with **5.20 ms engine startup**, **72.7 ms cold Metal + custom MSL shader first frame**, and **~127 FPS (`7.86 ms`) animated chart morphs**.

[Highlights](#highlights) · [Screenshots](#screenshots) · [Performance](#performance) · [Architecture](#architecture) · [Build & Run](#build-and-run)

</div>

## Highlights

Drop any **CSV, TSV, Excel (`.xlsx`), JSON/NDJSON, or Parquet** file onto Tracer and understand it in seconds.

- **Instant Auto-Overview:** Opening or dropping a dataset immediately profiles every column, selects the best lead visualization, surfaces 4 key summary metrics, highlights a concrete data-backed takeaway, and suggests 3 contextual next steps.
- **Natural Language as a Live Lens:** Press `/` or `⌘K` to focus the floating frosted-glass command pill. Queries mutate the active view directly (chart type, axes, aggregation, filters, comparisons, sorting, or switching to rows) with instant `⌘Z` undo — no cluttered chatbot transcript.
- **Local-First + Optional Gemini Decisions 2:** Everything works offline out of the box with a sub-millisecond deterministic parser. On first run, an optional onboarding sheet lets you add a **Gemini API key** (stored in macOS Keychain) for **Google Gemini Decisions 2** (`gemini-decision-2`, `v1beta/decisions`) — or switch to OpenAI in `⌘,` Settings. Raw datasets stay in local DuckDB.
- **Direct Manipulation & Progressive Disclosure:** Click inline chart controls (`Line`, `Sum of Pop`, `by Year`, `Compare`, `⋯`) for frosted popovers, hover any bar or vertex for anchored tooltips, or click a data point to filter, exclude, compare, or slide open a frosted drawer of the exact matching source rows.
- **Virtualized 1M+ Row Table (`⌘2`):** Blood UI's Fenwick-tree `ui.VList` streams windowed DuckDB slices with click-to-sort headers, type hints, and right-aligned formatted numbers.
- **Multi-Dataset Vertical Sidebar (`⌘\`):** Open or drop multiple datasets simultaneously, switch tabs cleanly, and close tabs to release DuckDB memory.
- **Obsidian, Black Chrome & Red Chrome Metal Shaders:** Custom localized MSL fragment shaders loaded natively via `Window.reload_shaders` (`ObsidianChartPanel`, `RedChromeEdgeCard`, `BlackChromeSurface`, `RubyChromeButton`, `SculptedRedChromeBar`), cursor-reactive directional specular highlights, spring-driven chart/axis morphing, macOS Reduce Motion support, and adaptive rendering that sleeps at 0% GPU when idle or unfocused.

## Screenshots

<p align="center">
  <img src="assets/screenshots/explore-dark.png" alt="Tracer Explore Dark" width="49%" />
  <img src="assets/screenshots/explore-light.png" alt="Tracer Explore Light" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/popover-dark.png" alt="Tracer Direct Manipulation Popover" width="49%" />
  <img src="assets/screenshots/table-dark.png" alt="Tracer Virtualized Table" width="49%" />
</p>

<p align="center">
  <img src="assets/screenshots/multi-tab-dark.png" alt="Tracer Multi-Dataset Vertical Tabs" width="49%" />
  <img src="assets/screenshots/onboarding-dark.png" alt="Tracer First-Run BYOK Onboarding" width="49%" />
</p>

## Performance

Measured on Apple Silicon macOS (8 cores, 16 GB RAM) with `--opt 3` release builds (`./dist/tracer --profile` and `./dist/tracer --bench-startup`). DuckDB imports, queries, and optional AI calls execute off the UI thread on dedicated Blood worker tasks so the Metal frame loop stays responsive.

| Metric / Workload | Measured (`--opt 3`) | Details |
| --- | ---: | --- |
| **Native Binary / DMG Size** | **3.4 MB** (`21 MB` DMG) | Self-contained `Tracer.app` (58 MB incl. arm64 DuckDB v1.5.6) |
| **Cold Engine Startup** | **5.20 ms** · `24.4 MiB` RSS | Headless DuckDB v1.5.6 init |
| **Cold Metal First Frame + Shaders** | **72.73 ms** · `66.5 MiB` RSS | CoreText + `5.70 ms` MSL shader load + Metal present |
| **Animated Chart Morph (10 frames)** | **7.86 ms / frame** (~127 FPS) | Spring-interpolated data/axes + live Metal shaders |
| **Drop-to-First-Insight (Gapminder 1.7k)** | **20.68 ms** | `12.9 ms` import · `0.45 ms` overview · `5.8 ms` Metal |
| **Drop-to-First-Insight (10k × 7)** | **51.60 ms** | `37.8 ms` import · `2.4 ms` overview · `8.3 ms` Metal |
| **Drop-to-First-Insight (100k × 7)** | **278.48 ms** | `242.3 ms` import · `2.6 ms` overview · `13.9 ms` Metal |
| **Chart Switch / Filter Toggle (100k)** | **11.04 ms** / **14.01 ms** | Cached query + layout + custom Metal shaders |
| **Chart Switch / Filter Toggle (1M)** | **13.88 ms** / **21.28 ms** | Warm aggregation + Metal present |
| **Hover Redraw Deduplication** | **1 / 100 events** | 100 same-bar pointer moves trigger 1 state revision |
| **1M-Row `ui.VList` Jump to Row 500k** | **56.95 ms** | Windowed DuckDB fetch + virtualized list step |

## Keyboard Shortcuts

- `⌘O` — Open dataset (`CSV`, `TSV`, `XLSX`, `JSON`, `Parquet`)
- `⌘1` / `⌘2` — Switch between Chart and Table views
- `/` or `⌘K` — Focus the natural language lens pill
- `⌘\` — Toggle vertical dataset sidebar
- `⌘Z` / `⇧⌘Z` — Undo / Redo lens changes and filters
- `⌘,` — Open compact Settings modal
- `Esc` — Dismiss popovers, drawer, or modals

## Architecture

```text
workspace.blood
├── pkg/duckdb/       Native DuckDB v1.5.6 C DataChunk API bindings (linear handles, zero leaks)
├── pkg/net_curl/     Audited OS libcurl TLS 1.2+ HTTPS transport
├── pkg/macos_drop/   Native macOS NSDraggingDestination & Finder "Open With" shim with pipe wakeup
├── pkg/engine/       Multi-format ingest (CSV/TSV/XLSX/JSON/Parquet), KLL outliers, auto-overview, multi-series aggregate & windowed VList paging
├── pkg/ai/           Contextual Lens controller: sub-ms offline parser + Google Gemini Decisions 2 (`gemini-decision-2`) & optional OpenAI BYOK
├── pkg/viz/          Obsidian Optics dark/light palette, Heckbert 1-2-5 nice ticks, anchor hit-testing, SVG/PNG/CSV export
└── apps/tracer/      Native Blood UI desktop app (Metal Liquid Glass & frost, dual async workers, ui.VList table, Keychain BYOK)
```

## Build and Run

Requires Blood `v0.0.19+` and Xcode Command Line Tools 16.3+ on macOS Apple Silicon (or Clang 19 + Vulkan/Wayland/XCB/FreeType/HarfBuzz/Fontconfig dev packages on Linux).

```sh
# 1. Install Blood toolchain (if not installed)
curl -fsSLO https://github.com/anomalyco/blood/raw/HEAD/tools/install/install.sh && sh install.sh
export PATH="$HOME/.blood/bin:$PATH"

# 2. Fetch native DuckDB v1.5.6 C library
sh scripts/fetch-duckdb.sh

# 3. Verify workspace, typecheck, and run all native tests
blood pkg lock
blood check --all-errors
blood test --engine native

# 4. Build and run Tracer
blood build tracer.main --opt 3 -o dist/tracer
./dist/tracer --open assets/datasets/gapminder.csv

# 5. Package standalone macOS Tracer.app and DMG installer
sh scripts/bundle-macos.sh
```
