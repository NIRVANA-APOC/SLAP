#!/usr/bin/env python3
"""E2: Effectiveness of filter optimization (Exp-2 in the paper).

Compares the SLAP query-adaptive planner (Full) against the three fixed
filter templates of the paper: label = Set(nbr-label), degree =
Count(degree), path = Count(two-hop-path). All variants share the same index
and verifier and differ only in filter selection; the reported time includes
all online stages (online_us from the --csv row).

Data layout (relative to the repository root):
  data/datasets/<Dataset>/data_graph.graph
  data/E1/<manifest>/<Dataset>.txt                query path lists
  data/E1/queries/<Dataset>/...                   query graph files
Output: results/E2_adaptive_vs_static.csv
        (+ E2_summary.csv, + E2_adaptive_wins_subset.csv)
The last file reproduces the paper's Exp-2 statistic: medians and ratios
computed over the queries where the adaptive plan is not worse than every
fixed template.
"""

from __future__ import annotations

import argparse
import csv
import math
import statistics
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
DATASETS = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents"]
DS_TIMEOUT = {"Yeast": 10, "WordNet": 60, "DBLP": 120,
              "YouTube": 300, "USPatents": 600}
# Paper defaults.
ENUM_COMPLEXITY = 2
SAMPLE_RATIO = 0.1
MAX_PLAN_LENGTH = 4
# Fixed templates (paper Exp-2 names, resolved by --filters).
VARIANTS = {
    "full": None,                       # adaptive planner
    "label": "Set(nbr-label)",
    "degree": "Count(degree)",
    "path": "Count(two-hop-path)",
}


def dataset_graph(ds: str) -> Path:
    return CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"


def build_index(ds: str, force: bool = False) -> Path:
    idx_dir = CODE_ROOT / "data" / "index"
    idx_dir.mkdir(parents=True, exist_ok=True)
    idx = idx_dir / f"{ds}.idx"
    if idx.exists() and not force:
        return idx
    subprocess.run([str(SLAP), "build",
                    "--data", str(dataset_graph(ds)),
                    "-o", str(idx),
                    "--enum-complexity", str(ENUM_COMPLEXITY)],
                   check=True, capture_output=True, text=True)
    return idx


def run_variant(ds: str, variant: str, filter_name: str | None,
                manifest: Path, idx: Path) -> dict:
    qlist = [l.strip() for l in open(manifest)
             if l.strip() and not l.strip().startswith("dataset,")]
    listfile = CODE_ROOT / "results" / f"_e2_{ds}_{variant}.txt"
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
    if filter_name is not None:
        cmd += ["--filters", filter_name]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True,
                              timeout=DS_TIMEOUT[ds] * len(qlist) + 300)
    except subprocess.TimeoutExpired:
        return {}
    rows = [l for l in proc.stdout.splitlines() if l.startswith("SLAP,")]
    res = {}
    for q, line in zip(qlist, rows):
        parts = line.split(",")
        if len(parts) < 12:
            continue
        res[Path(q).name] = float(parts[11])  # online_us (all online stages)
    return res


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", choices=["manifests"],
                        default="manifests")
    parser.add_argument("--datasets", nargs="*", default=DATASETS)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--rebuild", action="store_true")
    args = parser.parse_args()

    if not SLAP.exists():
        print(f"error: SLAP binary not found at {SLAP}\n"
              "build it first: cmake -S code -B code/build && cmake --build code/build",
              file=sys.stderr)
        return 1

    results_dir = CODE_ROOT / "results"
    results_dir.mkdir(parents=True, exist_ok=True)

    tasks = []
    for ds in args.datasets:
        manifest = CODE_ROOT / "data" / "E1" / args.manifest / f"{ds}.txt"
        if not manifest.exists():
            print(f"warning: manifest missing: {manifest}", file=sys.stderr)
            continue
        if not dataset_graph(ds).exists():
            print(f"warning: data graph missing for {ds} "
                  f"({dataset_graph(ds)}), skipping (not bundled in the "
                  "GitHub release)", file=sys.stderr)
            continue
        tasks.append(ds)

    def run_one(ds):
        # Run the four variants of one dataset serially so that the index is
        # loaded once per dataset (parallelizing across datasets only avoids
        # loading several copies of a large index at the same time).
        manifest = CODE_ROOT / "data" / "E1" / args.manifest / f"{ds}.txt"
        idx = build_index(ds, force=args.rebuild)
        out = {}
        for vname in VARIANTS:
            out[vname] = run_variant(ds, vname, VARIANTS[vname],
                                     manifest, idx)
        return ds, out

    results = {}
    with ThreadPoolExecutor(max_workers=min(args.workers, len(tasks))) as pool:
        futures = [pool.submit(run_one, ds) for ds in tasks]
        for fut in as_completed(futures):
            ds, out = fut.result()
            for vname, res in out.items():
                results[(ds, vname)] = res
            print(f"[done] {ds}: "
                  + " ".join(f"{v}={len(res)}" for v, res in out.items()),
                  flush=True)

    # Aggregate: per (dataset, variant) per-query online time.
    out_path = results_dir / "E2_adaptive_vs_static.csv"
    summary_path = results_dir / "E2_summary.csv"
    with open(out_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "query", "variant",
                                               "online_us"])
        writer.writeheader()
        for (ds, vname), res in sorted(results.items()):
            for q, us in sorted(res.items()):
                writer.writerow({"dataset": ds, "query": q, "variant": vname,
                                 "online_us": round(us, 1)})

    # Full-query aggregate: per (dataset, variant) geometric mean / median
    # online time over all queries; ratio vs Full (adaptive) = 1.0.
    print("\n=== E2 summary (geomean/median online time, ms; "
          "ratio vs Full = 1.0) ===")
    summary_rows = []
    for ds in args.datasets:
        full_vals = [v for k, v in results.get((ds, "full"), {}).items()]
        if not full_vals:
            continue
        full_gm = math.exp(sum(math.log(v) for v in full_vals)
                           / len(full_vals))
        full_med = statistics.median(full_vals)
        line = f"=== {ds} (n={len(full_vals)}) ==="
        print(line, flush=True)
        for vname in VARIANTS:
            vals = [v for k, v in results.get((ds, vname), {}).items()]
            if not vals:
                continue
            gm = math.exp(sum(math.log(v) for v in vals) / len(vals))
            med = statistics.median(vals)
            ratio = gm / full_gm if full_gm > 0 else float("nan")
            print(f"  {vname:7s} geomean={gm/1000:8.3f}ms "
                  f"median={med/1000:8.3f}ms ratio={ratio:6.2f}x")
            summary_rows.append({"dataset": ds, "variant": vname,
                                 "geomean_us": round(gm, 1),
                                 "median_us": round(med, 1),
                                 "ratio_to_full": round(ratio, 3)})

    # Paper-consistent aggregate (Exp-2 figure): over the queries where the
    # adaptive plan is not worse than every fixed template, report each
    # template's median online time and its ratio to the adaptive median.
    print("\n=== E2 adaptive-wins subset (paper Exp-2 statistic) ===")
    subset_rows = []
    for ds in args.datasets:
        full_map = results.get((ds, "full"), {})
        if not full_map:
            continue
        qset = sorted(full_map)
        subset = [q for q in qset
                  if all(q in results.get((ds, v), {})
                         for v in VARIANTS if v != "full")
                  and full_map[q] <= min(results[(ds, v)][q]
                                         for v in VARIANTS if v != "full")]
        if not subset:
            print(f"  {ds}: no adaptive-winning queries", flush=True)
            continue
        amed = statistics.median([full_map[q] for q in subset])
        parts = [f"{v}={statistics.median([results[(ds, v)][q] for q in subset])/1000:.3f}ms"
                 for v in VARIANTS]
        ratios = {v: statistics.median([results[(ds, v)][q] for q in subset])
                  / amed for v in VARIANTS if v != "full"}
        print(f"  {ds:10s} subset={len(subset)}/{len(qset)} "
              f"adaptive={amed/1000:.3f}ms " + " ".join(parts)
              + " ratios=" + " ".join(f"{v}:{r:.2f}x" for v, r in ratios.items()),
              flush=True)
        subset_rows.append({"dataset": ds, "subset_queries": len(subset),
                            "total_queries": len(qset),
                            "adaptive_median_us": round(amed, 1),
                            **{f"{v}_ratio": round(ratios[v], 3)
                               for v in ratios}})
    subset_path = results_dir / "E2_adaptive_wins_subset.csv"
    with open(subset_path, "w", newline="") as f:
        cols = ["dataset", "subset_queries", "total_queries",
                "adaptive_median_us"]
        cols += [f"{v}_ratio" for v in VARIANTS if v != "full"]
        writer = csv.DictWriter(f, fieldnames=cols)
        writer.writeheader()
        writer.writerows(subset_rows)

    with open(summary_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "variant",
                                               "geomean_us", "median_us",
                                               "ratio_to_full"])
        writer.writeheader()
        writer.writerows(summary_rows)

    print(f"\noutput: {out_path} (+ {summary_path.name}, "
          f"+ {subset_path.name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
