#!/usr/bin/env python3
"""Run 5-repeat native Tracer benchmarks on the exact same CSVs as pre-refactor baseline and write comparison."""

import argparse
import json
import os
import statistics
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
TRACER_BIN = REPO / "dist" / "tracer"
DEFAULT_DATASETS_DIR = Path(os.environ.get("TRACER_BENCH_DATASETS", str(REPO / "assets" / "datasets")))
PRE_FILE = REPO / "benchmarks" / "pre-refactor-baseline.json"
POST_FILE = REPO / "benchmarks" / "post-refactor-tracer.json"

WORKLOADS = ["gapminder", "small_10k", "wide_10k_50c", "medium_100k", "million_1m"]


def measure_startup(repeats: int = 5):
    lats, rsses = [], []
    for _ in range(repeats):
        p = subprocess.run([str(TRACER_BIN), "--bench-startup"], capture_output=True, text=True, check=True)
        d = json.loads(p.stdout.strip().splitlines()[-1])
        lats.append(float(d["startup_ms"]))
        rsses.append(float(d["peak_rss_mib"]))
    return {
        "runs": repeats,
        "median_ms": round(statistics.median(lats), 2),
        "range_ms": [round(min(lats), 2), round(max(lats), 2)],
        "median_rss_mib": round(statistics.median(rsses), 2),
    }


def main():
    parser = argparse.ArgumentParser(description="Benchmark native Tracer vs legacy Analytico baseline")
    parser.add_argument("--datasets-dir", type=Path, default=DEFAULT_DATASETS_DIR)
    args = parser.parse_args()
    datasets_dir = args.datasets_dir

    startup = measure_startup(5)
    workloads = {}
    for name in WORKLOADS:
        csv_path = datasets_dir / f"{name}.csv"
        if not csv_path.exists():
            continue
        trials = []
        for _ in range(5):
            p = subprocess.run([str(TRACER_BIN), "--bench", str(csv_path), name], capture_output=True, text=True, check=True)
            trials.append(json.loads(p.stdout.strip().splitlines()[-1]))
        workloads[name] = {
            "runs": len(trials),
            "rows": trials[0]["rows"],
            "columns": trials[0]["columns"],
            "file_size_mb": round(csv_path.stat().st_size / (1024 * 1024), 3),
            "ingest_median_ms": round(statistics.median(t["ingest_ms"] for t in trials), 2),
            "ingest_range_ms": [round(min(t["ingest_ms"] for t in trials), 2), round(max(t["ingest_ms"] for t in trials), 2)],
            "query_cold_median_ms": round(statistics.median(t["query_cold_ms"] for t in trials), 2),
            "query_warm_median_ms": round(statistics.median(t["query_warm_ms"] for t in trials), 3),
            "peak_rss_median_mib": round(statistics.median(t["peak_rss_mib"] for t in trials), 2),
            "chart_points": trials[0]["chart_points"],
            "checksum": round(trials[0]["checksum"], 4),
        }

    bin_mb = round(TRACER_BIN.stat().st_size / (1024 * 1024), 2)
    duckdb_mb = round((REPO / "pkg" / "duckdb" / "vendor" / "libduckdb.dylib").stat().st_size / (1024 * 1024), 2)

    report = {
        "system": "Tracer Native (Blood v0.0.19 + Blood UI Metal + Native DuckDB v1.5.6 C API)",
        "startup": startup,
        "executable_size_mb": {
            "tracer_binary_mb": bin_mb,
            "libduckdb_universal_mb": duckdb_mb,
        },
        "workloads": workloads,
    }
    POST_FILE.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    # Verify exact numerical parity against legacy baseline!
    pre = json.loads(PRE_FILE.read_text(encoding="utf-8"))
    print("=== STARTUP ===")
    print(f"Legacy backend-only: {pre['startup_backend_only']['median_ms']} ms / {pre['startup_backend_only']['median_rss_mib']} MiB")
    print(f"Tracer native app:   {startup['median_ms']} ms / {startup['median_rss_mib']} MiB  ({pre['startup_backend_only']['median_ms'] / max(startup['median_ms'], 0.01):.1f}x faster)")
    print("\n=== WORKLOADS (5 runs each, identical CSVs) ===")
    for name in WORKLOADS:
        if name not in workloads:
            continue
        a = pre["workloads"][name]
        b = workloads[name]
        sp = a["ingest_median_ms"] / max(b["ingest_median_ms"], 0.01)
        mem_drop = (1.0 - b["peak_rss_median_mib"] / a["peak_rss_median_mib"]) * 100.0
        parity = abs(a["checksum"] - b["checksum"]) < 0.05
        print(f"{name:14s}: ingest {a['ingest_median_ms']:7.1f}ms -> {b['ingest_median_ms']:7.1f}ms ({sp:4.2f}x) | cold {a['query_cold_median_ms']:.2f}->{b['query_cold_median_ms']:.2f}ms | warm {a['query_warm_median_ms']:.3f}->{b['query_warm_median_ms']:.3f}ms | RSS {a['peak_rss_median_mib']:5.1f}->{b['peak_rss_median_mib']:5.1f} MiB ({mem_drop:+.1f}%) | parity={parity}")


if __name__ == "__main__":
    main()
