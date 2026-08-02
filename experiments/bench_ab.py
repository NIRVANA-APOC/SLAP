"""Interleaved A/B benchmark: released baseline binary vs refactored binary.

Each pass alternates the two binaries over the same query list, so both
measurements see the same machine state.  The reported metric is the paper's
Online time (paper Sec. 5: feature + sampling + planning + filtering + matching
order + enumeration; both CSV formats are normalised, see bench_e1.py).

Usage:
  python3 experiments/bench_ab.py --repeats 7 \
      --baseline-binary results/slap-63bdfcd-localbuild \
      --baseline-index-dir index \
      --refactor-binary build/slap --refactor-index-dir index \
      --refactor-flags --depth 2
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import os
import platform
import shlex
import statistics
import subprocess
import sys
import time
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
DATASETS = ["Yeast", "WordNet", "DBLP", "YouTube", "USPatents",
            "Syn-Gau", "Syn-Uni", "Syn-Zipf"]
DATASETS_LARGE = ["Syn-Uni", "Syn-Gau", "Syn-Zipf"]
SAMPLE_RATIO = 0.1
MAX_PLAN_LENGTH = 4
OUTPUT_LIMIT = 1000000
TIMEOUT = 1000

def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()

def git_rev() -> str:
    try:
        return subprocess.run(["git", "-C", str(CODE_ROOT), "rev-parse", "HEAD"],
                              capture_output=True, text=True).stdout.strip()
    except Exception:
        return "unknown"

def dataset_graph(suite, ds):
    if suite == "e1":
        return CODE_ROOT / "data" / "datasets" / ds / "data_graph.graph"
    return CODE_ROOT / "data" / "e1_large" / "sun" / ds / "data_graph.graph"

def index_path(suite, ds, directory):
    name = f"{ds}.idx" if suite == "e1" else f"e1_large_{ds}.idx"
    return CODE_ROOT / "data" / directory / name

def queries_of(suite, ds):
    if suite == "e1":
        manifest = CODE_ROOT / "data" / "E1" / "manifests" / f"{ds}.txt"
        rels = [ln.strip() for ln in manifest.read_text().splitlines()
                if ln.strip() and not ln.strip().startswith("dataset,")]
        return [CODE_ROOT / r for r in rels]
    return sorted((CODE_ROOT / "data" / "e1_large" / "sun" / ds / "queries").glob("*.graph"))

def parse_rows(paths, stdout):
    rows = [ln for ln in stdout.splitlines() if ln.startswith("SLAP,")]
    if len(rows) != len(paths):
        raise RuntimeError(f"expected {len(paths)} rows, got {len(rows)}")
    out = {}
    for path, line in zip(paths, rows):
        parts = line.split(",")
        if len(parts) == 14:
            online = int(parts[11])
            embeddings = int(parts[3])
        else:
            online = int(parts[11]) + int(parts[12])
            embeddings = int(parts[3])
        out[path.name] = {"online_us": online, "embeddings": embeddings}
    return out

def run(binary, suite, ds, index_dir, flags, paths):
    listfile = CODE_ROOT / "results" / "bench_ab" / f"_{suite}_{ds}.txt"
    listfile.parent.mkdir(parents=True, exist_ok=True)
    listfile.write_text("\n".join(str(p) for p in paths) + "\n")
    cmd = [str(binary), "match", "--index", str(index_path(suite, ds, index_dir)),
           "--data", str(dataset_graph(suite, ds)), "--queries-file", str(listfile),
           "--sample-ratio", str(SAMPLE_RATIO),
           "--max-plan-length", str(MAX_PLAN_LENGTH),
           "--output-limit", str(OUTPUT_LIMIT),
           "--csv"] + list(flags)
    proc = subprocess.run(cmd, capture_output=True, text=True,
                          timeout=TIMEOUT * len(paths) + 1200, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"{binary} failed on {ds}: {proc.stderr[-1500:]}")
    return parse_rows(paths, proc.stdout)

def geomean(values):
    vals = [v for v in values if v > 0]
    return math.exp(sum(math.log(v) for v in vals) / len(vals)) if vals else 0.0

def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--suite", choices=["e1", "e1large", "all"], default="all")
    ap.add_argument("--datasets", nargs="*", default=None)
    ap.add_argument("--repeats", type=int, default=7)
    ap.add_argument("--baseline-binary", required=True)
    ap.add_argument("--baseline-index-dir", default="index")
    ap.add_argument("--baseline-flags", default="",
                    help="space-separated extra flags for the baseline binary")
    ap.add_argument("--refactor-binary", required=True)
    ap.add_argument("--refactor-index-dir", default="index")
    ap.add_argument("--refactor-flags", default="",
                    help="space-separated extra flags for the refactored binary")
    ap.add_argument("--outdir", default="results/ab")
    args = ap.parse_args()
    args.baseline_flags = shlex.split(args.baseline_flags)
    args.refactor_flags = shlex.split(args.refactor_flags)
    outdir = CODE_ROOT / args.outdir
    outdir.mkdir(parents=True, exist_ok=True)
    baseline_binary = Path(args.baseline_binary).resolve()
    refactor_binary = Path(args.refactor_binary).resolve()
    metadata = {
        "git_commit": git_rev(),
        "baseline_binary": str(baseline_binary),
        "baseline_binary_sha256": sha256_of(baseline_binary),
        "refactor_binary": str(refactor_binary),
        "refactor_binary_sha256": sha256_of(refactor_binary),
        "repeats": args.repeats,
        "config": {"sample_ratio": SAMPLE_RATIO,
                   "max_plan_length": MAX_PLAN_LENGTH,
                   "output_limit": OUTPUT_LIMIT,
                   "timeout_s": TIMEOUT,
                   "baseline_flags": args.baseline_flags,
                   "refactor_flags": args.refactor_flags},
        "host": {"platform": platform.platform(),
                 "machine": platform.machine(),
                 "cpu_count": os.cpu_count()},
        "started_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "metric": "paper Sec.5 Online time (feature+sampling+plan+filter+order+enumeration)",
        "comparison": "same-machine interleaved A/B; paper-reported numbers are not used",
    }
    print(f"[ab] refactor binary sha={metadata['refactor_binary_sha256'][:12]} "
          f"baseline binary sha={metadata['baseline_binary_sha256'][:12]} "
          f"commit={metadata['git_commit'][:12]}", flush=True)
    suites = ["e1", "e1large"] if args.suite == "all" else [args.suite]
    summary = []
    for suite in suites:
        datasets = args.datasets or (DATASETS if suite == "e1" else DATASETS_LARGE)
        for ds in datasets:
            paths = queries_of(suite, ds)
            base_passes, ref_passes = [], []
            for rep in range(args.repeats):
                base_passes.append(run(Path(args.baseline_binary).resolve(), suite,
                                       ds, args.baseline_index_dir,
                                       args.baseline_flags, paths))
                ref_passes.append(run(Path(args.refactor_binary).resolve(), suite,
                                      ds, args.refactor_index_dir,
                                      args.refactor_flags, paths))
            rows = []
            for name in sorted(base_passes[0]):
                base_vals = sorted(p[name]["online_us"] for p in base_passes)
                ref_vals = sorted(p[name]["online_us"] for p in ref_passes)
                base_med = base_vals[len(base_vals) // 2]
                ref_med = ref_vals[len(ref_vals) // 2]
                rows.append({"dataset": ds, "query": name,
                             "baseline_us": base_med, "refactor_us": ref_med,
                             "ratio": (ref_med / base_med) if base_med else 0.0,
                             "embeddings_baseline": base_passes[0][name]["embeddings"],
                             "embeddings_refactor": ref_passes[0][name]["embeddings"]})
            with open(outdir / f"per_query_{suite}_{ds}.csv", "w", newline="") as f:
                writer = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
                writer.writeheader()
                writer.writerows(rows)
            base_g = geomean([r["baseline_us"] for r in rows])
            ref_g = geomean([r["refactor_us"] for r in rows])
            base_m = statistics.median([r["baseline_us"] for r in rows])
            ref_m = statistics.median([r["refactor_us"] for r in rows])
            embedding_mismatch = sum(
                1 for r in rows if r["embeddings_baseline"] != r["embeddings_refactor"])
            entry = {"suite": suite, "dataset": ds, "n": len(rows),
                     "baseline_geomean_us": round(base_g, 1),
                     "refactor_geomean_us": round(ref_g, 1),
                     "geomean_ratio": round(ref_g / base_g, 4) if base_g else 0,
                     "baseline_median_us": round(base_m, 1),
                     "refactor_median_us": round(ref_m, 1),
                     "median_ratio": round(ref_m / base_m, 4) if base_m else 0,
                     "surviving_queries": sum(1 for r in rows if r["ratio"] != 0),
                     "embedding_mismatch": embedding_mismatch}
            summary.append(entry)
            print(f"  [{suite}] {ds:10s} n={len(rows):3d} "
                  f"geomean base={base_g/1000:8.3f}ms ref={ref_g/1000:8.3f}ms "
                  f"ratio={entry['geomean_ratio']:.3f} "
                  f"median ratio={entry['median_ratio']:.3f} "
                  f"emb_mismatch={embedding_mismatch}", flush=True)
    with open(outdir / "summary.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(summary[0].keys()))
        writer.writeheader()
        writer.writerows(summary)
    metadata["summary"] = summary
    metadata["finished_at"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    with open(outdir / "summary.json", "w") as f:
        json.dump(metadata, f, indent=2)

    failures = [e for e in summary
                if e["geomean_ratio"] > 1.02 or e["embedding_mismatch"] != 0]
    if failures:
        print("\nGATE FAILED:", file=sys.stderr)
        for e in failures:
            print(f"  {e['dataset']}: geomean_ratio={e['geomean_ratio']} "
                  f"emb_mismatch={e['embedding_mismatch']}", file=sys.stderr)
        return 1
    print("\nA/B gate passed on every dataset")
    return 0

if __name__ == "__main__":
    sys.exit(main())
