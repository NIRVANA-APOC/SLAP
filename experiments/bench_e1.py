"""E1 online-query-time benchmark harness (paired before/after comparison).

This is the timing gate for the paper-alignment refactor.  It runs the exact
E1 configuration of the paper (constructor depth d=2, sampling ratio
gamma=0.1, maximum plan length K=4) and records the per-query ``online_us``
reported by the SLAP binary's CSV mode.  ``online_us`` is the paper's online
time: feature + plan + filter + order + verify, excluding index/data loading.

Two suites:

  e1       the released E1 workload: 8 datasets x (50 real / 100 synthetic)
           queries from data/E1/manifests/, served by data/index/<DS>.idx.
  e1large  the 1e6-vertex synthetic E1 workload from data/e1_large/sun/:
           3 datasets x 100 queries (20 per query size), indices built on
           demand at data/index/e1_large_<DS>.idx.

Protocol: every measurement pass runs a whole dataset in one SLAP process;
passes are repeated --repeats times and the per-query median over the passes
is reported.  The same harness and arguments are used before and after the
refactor, so every per-query number is paired.

Example:
    python3 experiments/bench_e1.py --tag baseline --suite all --repeats 7
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import os
import platform
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
INDEX_DIR_OVERRIDE: str | None = None

ENUM_COMPLEXITY = 2
SAMPLE_RATIO = 0.1
MAX_PLAN_LENGTH = 4
LAMBDA_BUDGET = 2
OUTPUT_LIMIT = 1000000
TIMEOUT = 1000

DATASETS_E1 = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents",
               "Syn-Gau", "Syn-Uni", "Syn-Zipf"]
DATASETS_E1LARGE = ["Syn-Uni", "Syn-Gau", "Syn-Zipf"]

def dataset_graph(suite: str, ds: str) -> Path:
    if suite == "e1":
        return CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"
    return CODE_ROOT / "data" / "e1_large" / "sun" / ds / "data_graph.graph"

def index_path(suite: str, ds: str) -> Path:
    name = f"{ds}.idx" if suite == "e1" else f"e1_large_{ds}.idx"
    directory = INDEX_DIR_OVERRIDE or "index"
    return CODE_ROOT / "data" / directory / name

def queries_of(suite: str, ds: str) -> list[Path]:
    if suite == "e1":
        manifest = CODE_ROOT / "data" / "E1" / "manifests" / f"{ds}.txt"
        rels = [ln.strip() for ln in manifest.read_text().splitlines()
                if ln.strip() and not ln.strip().startswith("dataset,")]
        return [CODE_ROOT / r for r in rels]
    qdir = CODE_ROOT / "data" / "e1_large" / "sun" / ds / "queries"
    return sorted(qdir.glob("*.graph"))

def build_index(suite: str, ds: str, force: bool = False) -> Path:
    idx = index_path(suite, ds)
    idx.parent.mkdir(parents=True, exist_ok=True)
    if idx.exists() and not force:
        return idx
    cmd = [str(SLAP), "build",
           "--data", str(dataset_graph(suite, ds)),
           "-o", str(idx)]
    t0 = time.time()
    subprocess.run(cmd, check=True, capture_output=True, text=True)
    print(f"  [index] built {ds} in {time.time()-t0:.1f}s "
          f"({idx.stat().st_size / 1e6:.1f} MB)", flush=True)
    return idx

def run_pass(suite: str, ds: str, idx: Path, query_paths: list[Path],
             extra_flags: list[str]) -> list[dict]:
    listfile = CODE_ROOT / "results" / "bench" / f"_{suite}_{ds}.txt"
    listfile.parent.mkdir(parents=True, exist_ok=True)
    listfile.write_text("\n".join(str(p) for p in query_paths) + "\n")
    cmd = [str(SLAP), "match",
           "--index", str(idx),
           "--data", str(dataset_graph(suite, ds)),
           "--queries-file", str(listfile),
           "--sample-ratio", str(SAMPLE_RATIO),
           "--max-plan-length", str(MAX_PLAN_LENGTH),
           "--output-limit", str(OUTPUT_LIMIT),
           "--csv"] + MATCH_FLAGS + extra_flags
    proc = subprocess.run(cmd, capture_output=True, text=True,
                          timeout=TIMEOUT * len(query_paths) + 900)
    rows = [ln for ln in proc.stdout.splitlines() if ln.startswith("SLAP,")]
    if len(rows) != len(query_paths):
        raise RuntimeError(
            f"{ds}: expected {len(query_paths)} CSV rows, got {len(rows)}; "
            f"stderr tail: {proc.stderr[-2000:]}")
    out = []
    for path, line in zip(query_paths, rows):
        parts = line.split(",")
        if len(parts) < 12:
            raise RuntimeError(f"{ds}: malformed CSV row: {line}")
        if len(parts) == 14:

            online_us = int(parts[11])
            sample_us = int(parts[6])
            stage = {
                "load_us": int(parts[4]),
                "feature_us": int(parts[5]),
                "plan_us": int(parts[7]),
                "filter_us": int(parts[8]),
                "order_us": int(parts[9]),
                "verify_us": int(parts[10]),
                "profile_us": sample_us,
            }
            paper_online_us = online_us
        else:

            online_us = int(parts[11])
            paper_online_us = online_us + int(parts[12])
            stage = {
                "load_us": int(parts[4]),
                "feature_us": int(parts[5]),
                "plan_us": int(parts[6]),
                "filter_us": int(parts[7]),
                "order_us": int(parts[8]),
                "verify_us": int(parts[9]),
                "profile_us": int(parts[12]),
            }
        row = {
            "dataset": ds,
            "query": path.name,
            "total_us": int(parts[10]) if len(parts) == 13 else int(parts[13]),
            "online_us": online_us,
            "paper_online_us": paper_online_us,
            "embeddings": int(parts[3]),
            "status": "OK",
        }
        row.update(stage)
        out.append(row)
    return out

def geomean(values: list[float]) -> float:
    vals = [v for v in values if v > 0]
    if not vals:
        return 0.0
    return math.exp(sum(math.log(v) for v in vals) / len(vals))

def summarize(per_query_median: list[dict]) -> list[dict]:
    by_ds: dict[str, list[dict]] = {}
    for r in per_query_median:
        by_ds.setdefault(r["dataset"], []).append(r)
    rows = []
    for ds, rs in by_ds.items():
        vals = [float(r["online_us"]) for r in rs
                if r["status"] == "OK" and r["online_us"] > 0]
        paper_vals = [float(r["paper_online_us"]) for r in rs
                      if r["status"] == "OK" and r["paper_online_us"] > 0]
        if not vals:
            continue
        rows.append({
            "dataset": ds,
            "n": len(vals),
            "geomean_us": round(geomean(vals), 1),
            "median_us": round(statistics.median(vals), 1),
            "mean_us": round(statistics.mean(vals), 1),
            "paper_geomean_us": round(geomean(paper_vals), 1),
            "paper_median_us": round(statistics.median(paper_vals), 1),
            "paper_mean_us": round(statistics.mean(paper_vals), 1),
            "embeddings_sum": sum(r["embeddings"] for r in rs),
        })
    return rows

MATCH_FLAGS: list[str] = []

def git_rev() -> str:
    try:
        return subprocess.run(["git", "-C", str(CODE_ROOT), "rev-parse", "HEAD"],
                              capture_output=True, text=True).stdout.strip()
    except Exception:
        return "unknown"

def binary_sha256() -> str:
    h = hashlib.sha256()
    with open(SLAP, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tag", required=True,
                    help="measurement tag, e.g. baseline / refactored")
    ap.add_argument("--suite", choices=["e1", "e1large", "all"], default="all")
    ap.add_argument("--outdir", default=None,
                    help="output root (default results/<tag>/)")
    ap.add_argument("--repeats", type=int, default=7)
    ap.add_argument("--datasets", nargs="*", default=None)
    ap.add_argument("--rebuild-index", action="store_true")
    ap.add_argument("--extra-flags", nargs=argparse.REMAINDER, default=[],
                    help="extra flags passed to `slap match` (after all others)")
    ap.add_argument("--slap", default=None, help="SLAP binary (default build/slap)")
    ap.add_argument("--index-dir", default=None,
                    help="index directory under data/ (default index)")
    ap.add_argument("--match-flags", nargs=argparse.REMAINDER, default=[],
                    help="extra flags for every match invocation")
    global SLAP, INDEX_DIR_OVERRIDE, MATCH_FLAGS
    args = ap.parse_args()
    if args.slap:
        SLAP = Path(args.slap).resolve()
    if args.index_dir:
        INDEX_DIR_OVERRIDE = args.index_dir
    MATCH_FLAGS = list(args.match_flags)

    if not SLAP.exists():
        print(f"error: {SLAP} not built", file=sys.stderr)
        return 1
    outroot = Path(args.outdir) if args.outdir else CODE_ROOT / "results" / args.tag
    outroot.mkdir(parents=True, exist_ok=True)
    suites = ["e1", "e1large"] if args.suite == "all" else [args.suite]

    meta = {
        "tag": args.tag,
        "suite": args.suite,
        "repeats": args.repeats,
        "git_commit": git_rev(),
        "binary": str(SLAP),
        "binary_sha256": binary_sha256(),
        "config": {
            "enum_complexity_d": ENUM_COMPLEXITY,
            "sample_ratio_gamma": SAMPLE_RATIO,
            "max_plan_length_K": MAX_PLAN_LENGTH,
            "lambda_budget": LAMBDA_BUDGET,
            "output_limit": OUTPUT_LIMIT,
            "timeout_s": TIMEOUT,
            "extra_flags": args.extra_flags,
        },
        "host": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "cpu_count": os.cpu_count(),
        },
        "started_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
    }
    print(f"[bench] tag={args.tag} suites={suites} repeats={args.repeats} "
          f"commit={meta['git_commit'][:12]} binary={meta['binary_sha256'][:12]}",
          flush=True)

    all_summary = []
    for suite in suites:
        datasets = args.datasets or (DATASETS_E1 if suite == "e1" else DATASETS_E1LARGE)
        sdir = outroot / suite
        sdir.mkdir(parents=True, exist_ok=True)
        print(f"=== suite {suite}: {datasets} ===", flush=True)
        for ds in datasets:
            t0 = time.time()
            idx = build_index(suite, ds, force=args.rebuild_index)
            query_paths = queries_of(suite, ds)
            passes = []
            for rep in range(args.repeats):
                rows = run_pass(suite, ds, idx, query_paths, args.extra_flags)
                passes.append(rows)

            med = []
            for i, path in enumerate(query_paths):
                vals = sorted(p[i]["online_us"] for p in passes)
                paper_vals = sorted(p[i]["paper_online_us"] for p in passes)
                mid = vals[len(vals) // 2]
                base = dict(passes[0][i])
                base["online_us"] = mid
                base["paper_online_us"] = paper_vals[len(paper_vals) // 2]
                base["paper_reps"] = paper_vals
                base["reps"] = vals
                med.append(base)
            per_rep_path = sdir / f"per_query_rep_{ds}.csv"
            stage_cols = ["load_us", "feature_us", "plan_us", "filter_us",
                          "order_us", "verify_us", "profile_us"]
            with open(per_rep_path, "w", newline="") as f:
                w = csv.writer(f)
                w.writerow(["dataset", "query", "rep", "online_us",
                            "paper_online_us", "total_us",
                            "embeddings", "status"] + stage_cols)
                for rep, rows in enumerate(passes, 1):
                    for r in rows:
                        w.writerow([r["dataset"], r["query"], rep,
                                    r["online_us"], r["paper_online_us"],
                                    r["total_us"],
                                    r["embeddings"], r["status"]]
                                   + [r[c] for c in stage_cols])
            med_path = sdir / f"per_query_median_{ds}.csv"
            with open(med_path, "w", newline="") as f:
                w = csv.writer(f)
                w.writerow(["dataset", "query", "online_us",
                            "paper_online_us", "total_us",
                            "embeddings", "reps", "paper_reps"] + stage_cols)
                for r in med:
                    w.writerow([r["dataset"], r["query"], r["online_us"],
                                r["paper_online_us"], r["total_us"],
                                r["embeddings"],
                                ";".join(str(v) for v in r["reps"]),
                                ";".join(str(v) for v in r["paper_reps"])]
                               + [r[c] for c in stage_cols])
            summary = summarize(med)
            all_summary.extend(summary)
            g = summary[0] if summary else {}
            print(f"  [{suite}] {ds:10s} n={g.get('n', 0):3d} "
                  f"geomean={g.get('paper_geomean_us', 0)/1000:8.3f}ms "
                  f"median={g.get('paper_median_us', 0)/1000:8.3f}ms "
                  f"[online_us {g.get('geomean_us', 0)/1000:7.3f}ms] "
                  f"({time.time()-t0:.0f}s)", flush=True)

    with open(outroot / "summary.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["dataset", "n", "geomean_us",
                                          "median_us", "mean_us",
                                          "paper_geomean_us",
                                          "paper_median_us", "paper_mean_us",
                                          "embeddings_sum"])
        w.writeheader()
        w.writerows(all_summary)
    meta["finished_at"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    meta["summary"] = all_summary
    (outroot / "summary.json").write_text(json.dumps(meta, indent=2))
    print(f"[bench] wrote {outroot/'summary.csv'}", flush=True)
    return 0

if __name__ == "__main__":
    sys.exit(main())
