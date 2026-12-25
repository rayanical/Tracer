<div align="center">

<h1>
  <img src="assets/tracer-wordmark.svg" alt="Tracer" width="420" />
</h1>

**Apple Preview for datasets — a fast, native, local-first data explorer built in Blood, Blood UI, and embedded DuckDB.**

Zero Electron. Zero WebView. Zero local web servers. Compiles to a **3.6 MB native binary** (`21 MB` standalone macOS `.dmg` including DuckDB v1.5.6) with **78.6 ms cold Metal + custom MSL shader first frame**, **~110 FPS (`9.11 ms`) animated chart morphs**, and **6.36 ms 1M-row virtualized table jumps**.

[Highlights](#highlights) · [Screenshots](#screenshots) · [Performance](#performance) · [Architecture](#architecture) · [Build & Run](#build-and-run)

</div>

## Highlights

Drop any **CSV, TSV, Excel (`.xlsx`), JSON/NDJSON, or Parquet** file onto Tracer and understand it in seconds.

- **Instant Auto-Overview & `gpt-6-luna` Dataset Brief:** Opening or dropping a dataset immediately profiles every column, renders the best lead visualization and 4 reactive KPIs in ~20 ms, and asynchronously generates a concise 2-sentence plain-English dataset brief via **`gpt-6-luna`** (`/v1/responses`, `store: false`) that auto-tucks cleanly into the header `ⓘ` button.
- **Hybrid Natural Language Lens (`gemini-decision-2` + `gpt-6-luna`):** Press `/` or `⌘K` to focus the floating command bar. Visualization, filter, comparison, sort, and table commands route through **Gemini Decisions 2** (`gemini-decision-2`, ~170 ms) or the sub-millisecond offline parser directly to DuckDB, while analytical and explanatory questions (*"why did Oceania lead?"*, *"what anomalies should I check?"*) route to **`gpt-6-luna`** (`reasoning.effort: "medium"`, full token-budgeted session `ConversationContext`) grounded strictly in computed DuckDB numbers, with an inline Answer Card and 1-click `Visualize →` follow-ups.
- **Local-First Dual-Key BYOK:** Everything works offline out of the box. Save a **Gemini API key** and/or an **OpenAI API key** in macOS Keychain (`⌘,` Settings) so both coexist naturally—Gemini for fast chart routing, OpenAI `gpt-6-luna` for dataset briefs and grounded Q&A. Raw datasets never leave local DuckDB.
- **Direct Manipulation & Progressive Disclosure:** Click inline chart controls (`Line`, `Sum of Pop`, `by Year`, `Compare`, `⋯`) for frosted popovers, hover any bar or vertex for anchored tooltips, or click a data point to filter, exclude, compare, or slide open a frosted drawer of the exact matching source rows.
- **Virtualized 1M+ Row Table (`⌘2`):** Blood UI's Fenwick-tree `ui.VList` streams windowed DuckDB slices with click-to-sort headers, type hints, and right-aligned formatted numbers.
- **Multi-Dataset Vertical Sidebar (`⌘\`):** Open or drop multiple datasets simultaneously, switch tabs cleanly, and close tabs to release DuckDB memory.
- **Obsidian, Black Chrome & Red Chrome Metal Shaders + Raycast-Crisp Motion:** Custom localized MSL fragment shaders loaded natively via `Window.reload_shaders` (`ObsidianChartPanel`, `RedChromeEdgeCard`, `BlackChromeSurface`, `RubyChromeButton`, `SculptedRedChromeBar`), cursor-reactive directional specular highlights (0% idle GPU sleep), and zero-bounce `95–150 ms` `ui.motion` transitions across popovers, modals, drawers, segmented thumbs, and chart cross-fades with macOS Reduce Motion support.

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
| **Native Binary / DMG Size** | **3.6 MB** (`21 MB` DMG) | Self-contained `Tracer.app` (58 MB incl. arm64 DuckDB v1.5.6) |
| **Cold Metal First Frame + Shaders** | **78.63 ms** · `66.6 MiB` RSS | CoreText + `5.80 ms` MSL shader load + Metal present |
| **Animated Chart Morph (10 frames)** | **9.11 ms / frame** (~110 FPS) | Spring-interpolated data/axes + live Metal shaders |
| **Drop-to-First-Insight (Gapminder 1.7k)** | **22.88 ms** | `15.0 ms` import · `0.52 ms` overview · `6.05 ms` Metal |
| **Drop-to-First-Insight (10k × 7)** | **53.88 ms** | `42.4 ms` import · `0.70 ms` overview · `9.11 ms` Metal |
| **Drop-to-First-Insight (100k × 7)** | **310.94 ms** | `289.6 ms` import · `1.03 ms` overview · `18.0 ms` Metal |
| **Chart Switch / Filter Toggle (100k)** | **10.56 ms** / **12.98 ms** | Cached query + layout + custom Metal shaders |
| **Chart Switch / Filter Toggle (1M)** | **8.02 ms** / **18.25 ms** | Warm aggregation + Metal present |
| **Hover Redraw Deduplication** | **1 / 100 events** | 100 same-bar pointer moves trigger 1 state revision |
| **1M-Row `ui.VList` Jump to Row 500k** | **6.36 ms** | Keyset `_row_ordinal` DuckDB fetch + virtualized list step |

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
