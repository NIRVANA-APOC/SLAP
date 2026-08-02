#!/usr/bin/env python3
"""E5: Parameter sensitivity (EXP5 in the paper).

Scans the four key parameters one at a time on the three synthetic
v100k-s10-d20 graphs (10^5 vertices, 10^6 edges, 10 labels, average degree
20; Newman-Watts-Strogatz p=0.1, seed=42), each with 30 size-12
random-walk queries, reproducing the paper's Exp-5 setup:
  gamma              : sampling ratio       (--sample-ratio)
  max_filters (K)    : maximum plan length  (--max-plan-length)
  budget_factor (B)  : evaluation budget    (--budget-factor)
  enum_complexity (d): constructor depth    (--enum-complexity)
One parameter is varied at a time while the others stay at their defaults;
the sweep values and the defaults are read from the paper's parameter map
(data/E5/parameter_map.csv).

Reported metric: geometric mean of the per-query online time over the 30
queries. For gamma the planning-inclusive time (online + sampling/planning
overhead) is reported, because sampling/estimation overhead is the object of
study (matching the paper).

Data layout (relative to the repository root):
  data/E5/<Syn-{Gau,Uni,Zipf}-v100k-s10-d20>/data_graph.graph
  data/E5/<dataset>/queries/test/query_size12_*.graph
Output: results/E5_parameter_sensitivity.csv
"""

from __future__ import annotations

import argparse
import csv
import math
import statistics
import subprocess
import sys
import time
from pathlib import Path

CODE_ROOT = Path(__file__).resolve().parent.parent
SLAP = CODE_ROOT / "build" / "slap"
E5_DIR = CODE_ROOT / "data" / "E5"
PARAM_MAP = E5_DIR / "parameter_map.csv"
DATASETS = ["Syn-Gau-v100k-s10-d20", "Syn-Uni-v100k-s10-d20",
            "Syn-Zipf-v100k-s10-d20"]
PARAMS = ["gamma", "max_filters", "budget_factor", "enum_complexity"]
CLI_FLAG = {  # paper parameter name -> slap match flag
    "gamma": "--sample-ratio",
    "max_filters": "--max-plan-length",
    "budget_factor": "--budget-factor",
    "enum_complexity": "--enum-complexity",
}
# The gamma axis reports the planning-inclusive time (online + sampling and
# planning overhead); all other axes report the plain online time.
PLANNING_INCLUSIVE_PARAMS = {"gamma"}


def load_parameter_map() -> dict:
    """Return (sweep, defaults): {dataset: {parameter: [values]}} and
    {dataset: {parameter: default_value}}."""
    sweep: dict = {}
    defaults: dict = {}
    with open(PARAM_MAP) as f:
        for row in csv.DictReader(f):
            ds, p, value = row["dataset"], row["parameter"], row["value"]
            sweep.setdefault(ds, {}).setdefault(p, []).append(value)
            if row["is_default"] == "true":
                defaults.setdefault(ds, {})[p] = value
    return sweep, defaults


def data_graph(ds: str) -> Path:
    return E5_DIR / ds / "data_graph.graph"


def query_files(ds: str) -> list:
    test_dir = E5_DIR / ds / "queries" / "test"
    return sorted(test_dir.glob("query_size12_*.graph"))


def build_index(ds: str, depth: str) -> Path:
    # Normalize the depth read from the parameter map ("3.0" -> "3").
    depth_int = str(int(float(depth)))
    idx = CODE_ROOT / "data" / "index" / f"{ds}_d{depth_int}.idx"
    idx.parent.mkdir(parents=True, exist_ok=True)
    if not idx.exists():
        subprocess.run([str(SLAP), "build",
                        "--data", str(data_graph(ds)), "-o", str(idx),
                        "--enum-complexity", depth_int],
                       check=True, capture_output=True, text=True)
    return idx


def geomean(vals: list) -> float | None:
    return (math.exp(sum(math.log(v) for v in vals) / len(vals))
            if vals else None)


def run_queries(ds: str, idx: Path, qfiles: list,
                params: dict) -> tuple:
    """Return (online_geomean_us, planning_inclusive_geomean_us)."""
    listfile = CODE_ROOT / "results" / f"_e5_{ds}.txt"
    listfile.write_text("\n".join(str(q) for q in qfiles) + "\n")
    cmd = [str(SLAP), "match",
           "--index", str(idx),
           "--data", str(data_graph(ds)),
           "--queries-file", str(listfile),
           "--output-limit", "1000000",
           "--timeout", "120",
           "--csv"]
    for p, flag in CLI_FLAG.items():
        # enum_complexity is a build-time parameter (it is baked into the
        # index); only the online parameters are passed to match.
        if p in params and p != "enum_complexity":
            cmd += [flag, str(params[p])]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=1800)
    online, planning = [], []
    for line in proc.stdout.splitlines():
        if not line.startswith("SLAP,"):
            continue
        parts = line.split(",")
        if len(parts) < 13:
            continue
        # 10=total_us 11=online_us 12=profile_us
        online.append(float(parts[11]))
        planning.append(float(parts[11]) + float(parts[12]))
    return geomean(online), geomean(planning)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--datasets", nargs="*", default=DATASETS)
    parser.add_argument("--params", nargs="*", default=PARAMS)
    args = parser.parse_args()

    if not SLAP.exists():
        print(f"error: SLAP binary not found at {SLAP}\n"
              "build it first: cmake -S code -B code/build && cmake --build code/build",
              file=sys.stderr)
        return 1

    sweep, defaults = load_parameter_map()

    results_dir = CODE_ROOT / "results"
    results_dir.mkdir(parents=True, exist_ok=True)

    rows = []
    for ds in args.datasets:
        if ds not in sweep:
            print(f"warning: dataset {ds} not in parameter map, skipping",
                  file=sys.stderr)
            continue
        qfiles = query_files(ds)
        if not qfiles:
            print(f"warning: no queries for {ds}, skipping", file=sys.stderr)
            continue
        for param in args.params:
            if param not in sweep[ds]:
                continue
            # The enum_complexity sweep needs an index per depth; all other
            # sweeps reuse the default-depth index.
            depth = (defaults[ds]["enum_complexity"] if param != "enum_complexity"
                     else None)
            for value in sweep[ds][param]:
                kwargs = dict(defaults[ds])
                kwargs[param] = value
                if param == "enum_complexity":
                    depth = value
                idx = build_index(ds, depth)
                t0 = time.time()
                online_gm, planning_gm = run_queries(ds, idx, qfiles, kwargs)
                if param in PLANNING_INCLUSIVE_PARAMS:
                    metric = "planning_inclusive"
                    main_gm = planning_gm
                else:
                    metric = "online"
                    main_gm = online_gm
                rows.append({
                    "dataset": ds, "parameter": param, "value": value,
                    "is_default": str(value == defaults[ds][param]).lower(),
                    "queries": len(qfiles), "metric": metric,
                    "online_geomean_us":
                        "" if online_gm is None else round(online_gm, 1),
                    "planning_inclusive_geomean_us":
                        "" if planning_gm is None else round(planning_gm, 1),
                })
                if online_gm is None:
                    print(f"[done] {ds} {param}={value}: n/a",
                          flush=True)
                else:
                    print(f"[done] {ds} {param}={value}: "
                          f"online={online_gm/1000:.3f}ms "
                          f"planning={planning_gm/1000:.3f}ms "
                          f"({time.time()-t0:.1f}s)", flush=True)

    # relative_to_default_geomean: main metric of each point divided by the
    # main metric of the default point of the same (dataset, parameter).
    def main_gm(r: dict):
        key = ("planning_inclusive_geomean_us"
               if r["parameter"] in PLANNING_INCLUSIVE_PARAMS
               else "online_geomean_us")
        if not r[key]:
            return None
        return float(r[key])

    for r in rows:
        base = None
        for d in rows:
            if (d["dataset"] == r["dataset"]
                    and d["parameter"] == r["parameter"]
                    and d["is_default"] == "true"):
                base = main_gm(d)
                break
        r["relative_to_default_geomean"] = (
            "" if base is None or main_gm(r) is None
            else round(main_gm(r) / base, 6))

    out_path = results_dir / "E5_parameter_sensitivity.csv"
    with open(out_path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["dataset", "parameter", "value",
                                               "is_default", "queries",
                                               "metric", "online_geomean_us",
                                               "planning_inclusive_geomean_us",
                                               "relative_to_default_geomean"])
        writer.writeheader()
        writer.writerows(rows)

    # Summary: per (dataset, parameter) the geometric-mean online time by
    # parameter value, normalized to the default value (=1.0).
    print("\n=== E5 summary (geomean online time, ms; "
          "relative to default = 1.0) ===")
    for ds in args.datasets:
        for param in args.params:
            sel = [r for r in rows if r["dataset"] == ds
                   and r["parameter"] == param]
            if not sel:
                continue
            sel.sort(key=lambda r: float(r["value"]))
            default_row = next((r for r in sel if r["is_default"] == "true"),
                               None)
            if default_row is None:
                continue
            base = main_gm(default_row)
            if base is None:
                continue
            msg = " ".join(
                f"{r['value']}="
                f"{main_gm(r)/1000 if main_gm(r) is not None else float('nan'):.3f}ms"
                f"(x{main_gm(r)/base if main_gm(r) is not None else float('nan'):.2f})"
                for r in sel)
            print(f"  {ds} {param}: {msg}", flush=True)

    print(f"\noutput: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
