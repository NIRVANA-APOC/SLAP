"""E1 correctness gate: refactored SLAP vs the pre-refactor baseline.

For every query of the E1 (and E1-large) workloads this script

  1. runs the new binary with --check-safety (planned plan vs empty plan
     embedding-count consistency), and
  2. compares the embedding count with the paired baseline value recorded in
     results/baseline/ (per_query_median_<DS>.csv).

Exit code 0 iff every query agrees.
"""
from __future__ import annotations

import argparse
import csv
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"

DATASETS_E1 = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents",
               "Syn-Gau", "Syn-Uni", "Syn-Zipf"]
DATASETS_E1LARGE = ["Syn-Uni", "Syn-Gau", "Syn-Zipf"]
TIMEOUT = 1000
OUTPUT_LIMIT = 1000000

def graph_path(suite: str, ds: str) -> Path:
    if suite == "e1":
        return CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"
    return CODE_ROOT / "data" / "e1_large" / "sun" / ds / "data_graph.graph"

def index_path(suite: str, ds: str) -> Path:
    name = f"{ds}.idx" if suite == "e1" else f"e1_large_{ds}.idx"
    return CODE_ROOT / "data" / "index" / name

def queries_of(suite: str, ds: str) -> list[Path]:
    if suite == "e1":
        manifest = CODE_ROOT / "data" / "E1" / "manifests" / f"{ds}.txt"
        rels = [ln.strip() for ln in manifest.read_text().splitlines()
                if ln.strip() and not ln.strip().startswith("dataset,")]
        return [CODE_ROOT / r for r in rels]
    qdir = CODE_ROOT / "data" / "e1_large" / "sun" / ds / "queries"
    return sorted(qdir.glob("*.graph"))

def baseline_path(suite: str, ds: str) -> Path:
    if suite == "e1":
        return CODE_ROOT / "results" / "baseline" / "e1" / f"per_query_median_{ds}.csv"
    return CODE_ROOT / "results" / "baseline" / "e1large" / f"per_query_median_{ds}.csv"

def baseline_rows(suite: str, ds: str) -> dict[str, dict]:
    path = baseline_path(suite, ds)
    if not path.exists():
        print(f"  [warn] baseline CSV missing: {path}; "
              f"embedding comparison skipped", flush=True)
        return {}
    with open(path) as f:
        return {row["query"]: row for row in csv.DictReader(f)}

def build_index(suite: str, ds: str) -> Path:
    idx = index_path(suite, ds)
    idx.parent.mkdir(parents=True, exist_ok=True)
    if idx.exists():
        return idx
    cmd = [str(SLAP), "build", "--data", str(graph_path(suite, ds)),
           "-o", str(idx)]
    subprocess.run(cmd, check=True, capture_output=True, text=True)
    print(f"  [index] built {ds}", flush=True)
    return idx

def run_dataset(suite: str, ds: str) -> tuple[str, int, int, list[str]]:
    idx = build_index(suite, ds)
    paths = queries_of(suite, ds)
    listfile = CODE_ROOT / "results" / "verify" / f"_{suite}_{ds}.txt"
    listfile.parent.mkdir(parents=True, exist_ok=True)
    listfile.write_text("\n".join(str(p) for p in paths) + "\n")
    cmd = [str(SLAP), "match", "--index", str(idx),
           "--data", str(graph_path(suite, ds)),
           "--queries-file", str(listfile),
           "--sample-ratio", "0.1", "--max-plan-length", "4",
           "--output-limit", str(OUTPUT_LIMIT),
           "--csv", "--check-safety"]
    proc = subprocess.run(cmd, capture_output=True, text=True,
                          timeout=TIMEOUT * len(paths) + 600)
    if proc.returncode != 0:
        return ds, 0, len(paths), [
            f"{ds}: match process failed rc={proc.returncode}: "
            f"{proc.stderr[-2000:]}"]
    rows = [ln for ln in proc.stdout.splitlines() if ln.startswith("SLAP,")]
    baseline = baseline_rows(suite, ds)
    errors: list[str] = []
    checked = 0
    for path, line in zip(paths, rows):
        parts = line.split(",")
        embeddings = int(parts[3])
        base = baseline.get(path.name)
        if base is not None:
            base_embeddings = int(base["embeddings"])
            if base_embeddings != OUTPUT_LIMIT and embeddings != base_embeddings:
                errors.append(
                    f"{ds}/{path.name}: embeddings new={embeddings} "
                    f"baseline={base_embeddings}")
        if len(errors) > 20:
            break
        checked += 1
    safety_lines = [ln for ln in proc.stderr.splitlines()
                    if ln.startswith("safety_check:")]
    failed_safety = [ln for ln in safety_lines if "FAILED" in ln]
    errors.extend(failed_safety)
    return ds, checked, len(paths), errors

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--suite", choices=["e1", "e1large", "all"], default="e1")
    ap.add_argument("--datasets", nargs="*", default=None)
    ap.add_argument("--workers", type=int, default=4)
    args = ap.parse_args()
    suites = ["e1", "e1large"] if args.suite == "all" else [args.suite]
    total_errors: list[str] = []
    any_baseline = False
    for suite in suites:
        datasets = args.datasets or (DATASETS_E1 if suite == "e1" else DATASETS_E1LARGE)
        for ds in datasets:
            if baseline_path(suite, ds).exists():
                any_baseline = True
        print(f"=== {suite}: {datasets} ===", flush=True)
        with ThreadPoolExecutor(max_workers=args.workers) as pool:
            futures = [pool.submit(run_dataset, suite, ds) for ds in datasets]
            for future in futures:
                ds, checked, total, errors = future.result()
                print(f"  {ds:10s} checked={checked}/{total} "
                      f"errors={len(errors)}", flush=True)
                total_errors.extend(errors)
    if total_errors:
        print("\nERRORS:", file=sys.stderr)
        for error in total_errors:
            print("  " + error, file=sys.stderr)
        return 1
    if any_baseline:
        print("\nall E1 embeddings match the baseline and every safety check passed")
    else:
        print("\nall safety checks passed "
              "(baseline comparison skipped: no results/baseline CSVs)")
    return 0

if __name__ == "__main__":
    sys.exit(main())
