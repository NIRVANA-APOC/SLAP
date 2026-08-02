#!/usr/bin/env python3
"""E4: Offline cost (Exp-4 in the paper).

Builds the SLAP index for the eight datasets and reports the offline build
time (wall clock) and the index file size. Only the SLAP offline phase is
measured; no baseline is involved.

Data layout (relative to the repository root):
  data/datasets/<Dataset>/data_graph.graph
Output: results/E4_offline_cost.csv
"""

from __future__ import annotations

import argparse
import csv
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
DATASETS = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents",
            "Syn-Gau", "Syn-Uni", "Syn-Zipf"]
ENUM_COMPLEXITY = 2  # paper default constructor depth d


def build_one(ds: str, force: bool) -> dict:
    data_graph = CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"
    idx = CODE_ROOT / "data" / "index" / f"{ds}.idx"
    idx.parent.mkdir(parents=True, exist_ok=True)
    if idx.exists() and not force:
        index_bytes = idx.stat().st_size
        return {"dataset": ds, "offline_us": "", "offline_s": "",
                "index_bytes": index_bytes, "index_mb": index_bytes / 1048576,
                "status": "cached"}
    t0 = time.time()
    proc = subprocess.run([str(SLAP), "build",
                           "--data", str(data_graph),
                           "-o", str(idx),
                           "--enum-complexity", str(ENUM_COMPLEXITY)],
                          capture_output=True, text=True)
    wall_s = time.time() - t0
    if proc.returncode != 0:
        return {"dataset": ds, "offline_us": "", "offline_s": "",
                "index_bytes": "", "index_mb": "", "status": "ERROR"}
    m = re.search(r"index_file_bytes=(\d+)", proc.stdout)
    index_bytes = int(m.group(1)) if m else idx.stat().st_size
    return {"dataset": ds, "offline_us": int(wall_s * 1e6),
            "offline_s": round(wall_s, 3), "index_bytes": index_bytes,
            "index_mb": round(index_bytes / 1048576, 2), "status": "OK"}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--datasets", nargs="*", default=DATASETS)
    parser.add_argument("--workers", type=int, default=2)
    parser.add_argument("--rebuild", action="store_true")
    args = parser.parse_args()

    if not SLAP.exists():
        print(f"error: SLAP binary not found at {SLAP}\n"
              "build it first: cmake -S code -B code/build && cmake --build code/build",
              file=sys.stderr)
        return 1

    results_dir = CODE_ROOT / "results"
    results_dir.mkdir(parents=True, exist_ok=True)

    rows = []
    datasets = []
    for ds in args.datasets:
        if not (CODE_ROOT / "data" / "datasets" / ds
                / "data_graph.graph").exists():
            print(f"warning: data graph missing for {ds}, skipping "
                  "(not bundled in the GitHub release)", file=sys.stderr)
            continue
        datasets.append(ds)
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        futures = {pool.submit(build_one, ds, args.rebuild): ds
                   for ds in datasets}
        for fut in as_completed(futures):
            row = fut.result()
            rows.append(row)
            print(f"[done] {row['dataset']}: offline={row.get('offline_s')}s "
                  f"index={row.get('index_mb')}MB status={row.get('status')}",
                  flush=True)

    out_path = results_dir / "E4_offline_cost.csv"
    with open(out_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "offline_us",
                                               "offline_s", "index_bytes",
                                               "index_mb", "status"])
        writer.writeheader()
        for r in sorted(rows, key=lambda x: x["dataset"]):
            writer.writerow(r)

    print("\n=== E4 summary ===")
    for r in sorted(rows, key=lambda x: x["dataset"]):
        print(f"  {r['dataset']:10s} offline={r.get('offline_s')}s "
              f"index={r.get('index_mb')}MB")
    print(f"\noutput: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
