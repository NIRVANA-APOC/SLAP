#!/usr/bin/env python3
"""E3: Scalability (Exp-3 in the paper).

Scans the four factors (vertex count, average degree, label cardinality,
query size) over the synthetic-graph variants under data/E3/ (66 variants of
Syn-Gau / Syn-Uni / Syn-Zipf). For each variant it builds the SLAP index and
runs the variant's query set, then reports per-factor growth factors of the
geometric-mean online time relative to the smallest factor value.

Data layout (relative to the repository root):
  data/E3/<Syn-{Gau,Uni,Zipf}-{factor}-{value}>/data_graph.graph
  data/E3/<variant>/queries/{calibration,test}/*.graph
Output: results/E3_scalability.csv (+ E3_summary.csv)
"""

from __future__ import annotations

import argparse
import csv
import gzip
import math
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
E3_DIR = CODE_ROOT / "data" / "E3"
FACTORS = ["vertex_count", "average_degree", "label_cardinality", "query_size"]
ENUM_COMPLEXITY = 2
SAMPLE_RATIO = 0.1
MAX_PLAN_LENGTH = 4
VARIANT_RE = re.compile(r"^Syn-(Gau|Uni|Zipf)-(.+)-(.+)$")


def parse_variant(name: str):
    m = VARIANT_RE.match(name)
    if not m:
        return None
    dist, factor, value = m.group(1), m.group(2), m.group(3)
    return dist, factor, value


def resolve_data_graph(variant_dir: Path):
    """Return a readable path to the variant's data graph.

    The repo stores E3 data graphs gzip-compressed (data_graph.graph.gz) to
    stay within GitHub's per-file size limit.  If only the .gz file is
    present, it is decompressed into a temporary directory and that path is
    returned; the caller removes the temporary directory when done.
    """
    plain = variant_dir / "data_graph.graph"
    if plain.exists():
        return plain
    gz = variant_dir / "data_graph.graph.gz"
    if not gz.exists():
        return None
    tmp_dir = Path(tempfile.mkdtemp(prefix="slap_e3_"))
    target = tmp_dir / "data_graph.graph"
    with gzip.open(gz, "rb") as fin, open(target, "wb") as fout:
        shutil.copyfileobj(fin, fout)
    return target


def run_variant(variant_dir: Path) -> list:
    name = variant_dir.name
    parsed = parse_variant(name)
    if parsed is None:
        return []
    dist, factor, value = parsed
    data_graph = resolve_data_graph(variant_dir)
    if data_graph is None:
        return []
    cleanup_dir = None
    if data_graph != variant_dir / "data_graph.graph":
        cleanup_dir = data_graph.parent
    try:
        idx = CODE_ROOT / "data" / "index" / f"{name}.idx"
        idx.parent.mkdir(parents=True, exist_ok=True)
        if not idx.exists():
            subprocess.run([str(SLAP), "build",
                            "--data", str(data_graph), "-o", str(idx),
                            "--enum-complexity", str(ENUM_COMPLEXITY)],
                           check=True, capture_output=True, text=True)
        # The paper's E3 variant set is the 30 test queries per variant; the
        # calibration queries are a separate offline calibration set and are
        # not part of the experiment.
        test_dir = variant_dir / "queries" / "test"
        qfiles = sorted(test_dir.rglob("*.graph")) if test_dir.exists() else []
        if not qfiles:
            return []
        listfile = CODE_ROOT / "results" / f"_e3_{name}.txt"
        listfile.write_text("\n".join(str(q) for q in qfiles) + "\n")
        cmd = [str(SLAP), "match",
               "--index", str(idx),
               "--data", str(data_graph),
               "--queries-file", str(listfile),
               "--sample-ratio", str(SAMPLE_RATIO),
               "--max-plan-length", str(MAX_PLAN_LENGTH),
               "--output-limit", "1000000",
               "--timeout", "60",
               "--csv"]
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True,
                                  timeout=60 * len(qfiles) + 300)
        except subprocess.TimeoutExpired:
            return [{"dataset": name, "distribution": dist, "factor": factor,
                     "value": value, "query": q.name, "online_us": "",
                     "status": "TIMEOUT"} for q in qfiles]
        rows = [l for l in proc.stdout.splitlines() if l.startswith("SLAP,")]
        out = []
        for q, line in zip(qfiles, rows):
            parts = line.split(",")
            if len(parts) < 12:
                continue
            out.append({"dataset": name, "distribution": dist, "factor": factor,
                        "value": value, "query": q.name,
                        "online_us": parts[11], "status": "OK"})
        return out
    finally:
        if cleanup_dir is not None:
            shutil.rmtree(cleanup_dir, ignore_errors=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--factors", nargs="*", default=FACTORS)
    parser.add_argument("--distributions", nargs="*",
                        default=["Gau", "Uni", "Zipf"])
    parser.add_argument("--workers", type=int, default=4)
    args = parser.parse_args()

    if not SLAP.exists():
        print(f"error: SLAP binary not found at {SLAP}\n"
              "build it first: cmake -S code -B code/build && cmake --build code/build",
              file=sys.stderr)
        return 1

    results_dir = CODE_ROOT / "results"
    results_dir.mkdir(parents=True, exist_ok=True)

    variants = []
    for d in sorted(E3_DIR.iterdir()):
        if not d.is_dir() or d.name == "syn_1e6_indexes":
            continue
        parsed = parse_variant(d.name)
        if parsed is None:
            continue
        dist, factor, value = parsed
        if factor not in args.factors or dist not in args.distributions:
            continue
        variants.append(d)
    print(f"variants to run: {len(variants)}", flush=True)

    all_rows = []
    with ThreadPoolExecutor(max_workers=min(args.workers, len(variants))) as pool:
        futures = {pool.submit(run_variant, d): d for d in variants}
        for fut in as_completed(futures):
            d = futures[fut]
            rows = fut.result()
            all_rows.extend(rows)
            ok = sum(1 for r in rows if r["status"] == "OK")
            print(f"[done] {d.name}: {ok}/{len(rows)} queries", flush=True)

    out_path = results_dir / "E3_scalability.csv"
    with open(out_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "distribution",
                                               "factor", "value", "query",
                                               "online_us", "status"])
        writer.writeheader()
        for r in sorted(all_rows, key=lambda x: (x["dataset"], x["query"])):
            writer.writerow(r)

    # Summary: per (distribution, factor) geometric-mean online time by
    # factor value, plus the growth factor relative to the smallest value.
    print("\n=== E3 summary (geometric mean online time, ms) ===")
    summary_rows = []
    groups = {}
    for r in all_rows:
        if r["status"] != "OK" or not r["online_us"]:
            continue
        key = (r["distribution"], r["factor"], r["value"])
        groups.setdefault(key, []).append(float(r["online_us"]))
    geomeans = {k: math.exp(sum(math.log(v) for v in vs) / len(vs))
                for k, vs in groups.items()}
    for dist in args.distributions:
        for factor in args.factors:
            sel = [(k, v) for k, v in geomeans.items()
                   if k[0] == dist and k[1] == factor]
            if not sel:
                continue
            sel.sort(key=lambda kv: kv[0][2])
            base = sel[0][1]
            msg = f"  {dist} {factor}: " + " ".join(
                f"{value}={gm/1000:.3f}ms(x{gm/base:.2f})"
                for (_, _, value), gm in sel)
            print(msg, flush=True)
            for (_, _, value), gm in sel:
                summary_rows.append({"distribution": dist, "factor": factor,
                                     "value": value,
                                     "geomean_us": round(gm, 1),
                                     "growth_vs_base": round(gm / base, 3)})
    with open(results_dir / "E3_summary.csv", "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["distribution", "factor",
                                               "value", "geomean_us",
                                               "growth_vs_base"])
        writer.writeheader()
        writer.writerows(summary_rows)

    print(f"\noutput: {out_path} (+ E3_summary.csv)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
