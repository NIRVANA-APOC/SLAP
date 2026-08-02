#!/usr/bin/env python3
"""E1: SLAP overall performance (Exp-1 in the paper).

Runs the SLAP offline build (index) and online match on the eight datasets
(Yeast/WordNet/DBLP/YouTube/USPatents and the three synthetic graphs) with
the paper's default configuration (constructor depth d=2, sampling ratio
gamma=10%, maximum plan length K=4), and reports per-query and per-dataset
online execution times. Baselines are NOT part of this script: only the SLAP
parameters are retained, per the release policy. Datasets whose data graph is
not bundled in the GitHub release (YouTube, USPatents) are skipped
automatically.

Data layout (relative to the repository root):
  data/datasets/<Dataset>/data_graph.graph      data graphs (SUN format)
  data/E1/<manifest>/<Dataset>.txt              query path lists
  data/E1/queries/<Dataset>/...                 query graph files
Output: results/E1_overall_performance.csv
"""

from __future__ import annotations

import argparse
import csv
import math
import os
import statistics
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
DATASETS = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents",
            "Syn-Gau", "Syn-Uni", "Syn-Zipf"]
DS_TIMEOUT = {  # per-query timeout (s) by dataset size
    "Yeast": 10, "Syn-Gau": 30, "Syn-Uni": 30, "Syn-Zipf": 30,
    "WordNet": 60, "DBLP": 120, "YouTube": 300, "USPatents": 600,
}
# Paper defaults (sec-exp.tex SLAP configuration).
ENUM_COMPLEXITY = 2   # constructor depth d
SAMPLE_RATIO = 0.1    # sampling ratio gamma
MAX_PLAN_LENGTH = 4   # maximum plan length K


def dataset_graph(ds: str) -> Path:
    return CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"


def build_index(ds: str, force: bool = False) -> Path:
    idx_dir = CODE_ROOT / "data" / "index"
    idx_dir.mkdir(parents=True, exist_ok=True)
    idx = idx_dir / f"{ds}.idx"
    if idx.exists() and not force:
        return idx
    cmd = [str(SLAP), "build",
           "--data", str(dataset_graph(ds)),
           "-o", str(idx),
           "--enum-complexity", str(ENUM_COMPLEXITY)]
    subprocess.run(cmd, check=True, capture_output=True, text=True)
    return idx


def run_queries(ds: str, manifest: Path, idx: Path, workers: int,
                out_rows: list) -> None:
    qlist = [l.strip() for l in open(manifest)
             if l.strip() and not l.strip().startswith("dataset,")]
    listfile = CODE_ROOT / "results" / f"_queries_{ds}.txt"
    listfile.write_text("\n".join(str(CODE_ROOT / q) for q in qlist) + "\n")
    cmd = [str(SLAP), "match",
           "--index", str(idx),
           "--data", str(dataset_graph(ds)),
           "--queries-file", str(listfile),
           "--sample-ratio", str(SAMPLE_RATIO),
           "--max-plan-length", str(MAX_PLAN_LENGTH),
           "--output-limit", "1000000",
           "--timeout", str(DS_TIMEOUT[ds]),
           "--csv"]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True,
                              timeout=DS_TIMEOUT[ds] * len(qlist) + 300)
    except subprocess.TimeoutExpired:
        for q in qlist:
            out_rows.append({"dataset": ds, "query": Path(q).name,
                             "online_us": "", "total_us": "", "embeddings": "",
                             "status": "TIMEOUT"})
        return
    rows = [l for l in proc.stdout.splitlines() if l.startswith("SLAP,")]
    for q, line in zip(qlist, rows):
        parts = line.split(",")
        if len(parts) < 12:
            continue
        # 0=template 1=empty 2=candidates 3=embeddings 4..9=stage_us
        # 10=total_us 11=online_us 12=profile_us
        out_rows.append({
            "dataset": ds,
            "query": Path(q).name,
            "online_us": parts[11],
            "total_us": parts[10],
            "embeddings": parts[3],
            "status": "OK",
        })


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", choices=["manifests"],
                        default="manifests",
                        help="query manifest directory under data/E1/")
    parser.add_argument("--datasets", nargs="*", default=DATASETS,
                        help="subset of datasets to run (default: all 8)")
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--rebuild", action="store_true",
                        help="rebuild indexes even if they exist")
    args = parser.parse_args()

    if not SLAP.exists():
        print(f"error: SLAP binary not found at {SLAP}\n"
              "build it first: cmake -S code -B code/build && cmake --build code/build",
              file=sys.stderr)
        return 1

    results_dir = CODE_ROOT / "results"
    results_dir.mkdir(parents=True, exist_ok=True)
    out_rows: list = []
    tasks = []
    for ds in args.datasets:
        if ds not in DS_TIMEOUT:
            print(f"warning: unknown dataset {ds}, skipping", file=sys.stderr)
            continue
        manifest = CODE_ROOT / "data" / "E1" / args.manifest / f"{ds}.txt"
        if not manifest.exists():
            print(f"warning: manifest missing: {manifest}", file=sys.stderr)
            continue
        if not dataset_graph(ds).exists():
            print(f"warning: data graph missing for {ds} "
                  f"({dataset_graph(ds)}), skipping (not bundled in the "
                  "GitHub release)", file=sys.stderr)
            continue
        tasks.append((ds, manifest))

    def run_one(task):
        ds, manifest = task
        t0 = time.time()
        idx = build_index(ds, force=args.rebuild)
        rows: list = []
        run_queries(ds, manifest, idx, args.workers, rows)
        return ds, rows, time.time() - t0

    all_rows = []
    with ThreadPoolExecutor(max_workers=min(args.workers, len(tasks))) as pool:
        futures = [pool.submit(run_one, t) for t in tasks]
        for fut in as_completed(futures):
            ds, rows, elapsed = fut.result()
            all_rows.extend(rows)
            ok = sum(1 for r in rows if r["status"] == "OK")
            print(f"[done] {ds}: {ok}/{len(rows)} queries, {elapsed:.1f}s",
                  flush=True)

    out_path = results_dir / "E1_overall_performance.csv"
    with open(out_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "query", "online_us",
                                               "total_us", "embeddings",
                                               "status"])
        writer.writeheader()
        for r in sorted(all_rows, key=lambda x: (x["dataset"], x["query"])):
            writer.writerow(r)

    # Per-dataset summary: geometric mean / median / mean online time over
    # successful queries. The paper's per-dataset E1 value is the geometric
    # mean of the per-query online_us, so it is reported first.
    print("\n=== E1 summary (online_us) ===")
    summary = {}
    by_ds = {}
    for r in all_rows:
        by_ds.setdefault(r["dataset"], []).append(r)
    for ds in args.datasets:
        vals = [float(r["online_us"]) for r in by_ds.get(ds, [])
                if r["status"] == "OK" and r["online_us"]]
        if not vals:
            continue
        med = statistics.median(vals)
        mean = statistics.mean(vals)
        gmean = math.exp(sum(math.log(v) for v in vals) / len(vals))
        summary[ds] = {"n": len(vals), "median_us": med, "mean_us": mean,
                       "geomean_us": gmean}
        print(f"  {ds:10s} n={len(vals):3d} geomean={gmean/1000:8.3f}ms "
              f"median={med/1000:8.3f}ms mean={mean/1000:8.3f}ms")
    with open(results_dir / "E1_summary.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "n", "geomean_us",
                                               "median_us", "mean_us"])
        writer.writeheader()
        for ds, s in summary.items():
            writer.writerow({"dataset": ds, "n": s["n"],
                             "geomean_us": round(s["geomean_us"], 1),
                             "median_us": round(s["median_us"], 1),
                             "mean_us": round(s["mean_us"], 1)})

    print(f"\noutput: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
