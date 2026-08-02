# SLAP: Safe Filter Optimization for Subgraph Matching

This repository contains the implementation of the paper

> **SLAP: Safe Filter Optimization for Subgraph Matching**
> Xueli Liu, Li Wan, Jiake Ge, Xin Wang, Wenjun Wang, Shuai Ma

SLAP is a filter-generation and filter-planning framework for exact subgraph
matching.  Starting from a safe filter-function algebra, it builds a
query-specific filter space, estimates each filter's pruning benefit and
evaluation cost on a shared sample, selects an ordered filter plan, and applies
the plan before an unchanged exact subgraph-matching verifier (LFTJ_EXT).

The code follows the paper's structure and terminology:

| Paper | Code |
|---|---|
| Sec. 2 Preliminaries (`G`, `Q`, rooted local structure) | `src/preliminaries/` |
| Sec. 3 Safe Filter Function Algebra (`H_SLAP = Closure(P, Ω)`) | `src/local_structure/`, `src/abstraction/`, `src/algebra/` |
| Sec. 4.1 Filter Space Construction, Algorithm 1 `FS_Gen` | `src/function_space/` |
| Sec. 4.2 Benefit/Cost Estimation | `src/estimation/`, `src/index/` |
| Sec. 4.3 Filter Plan Optimization, Algorithm 2 `GreedyFilterPlan` | `src/planning/` |
| Sec. 4.4 Filter Execution (`C_0 → C_π`) and verification | `src/execution/`, `src/verify/` |


## Repository structure

```
src/
  preliminaries/     data/query graphs, SUN reader, graph primitives
  local_structure/   LS_r(X,u), rooted patterns, local-structure library L(Q)
  abstraction/       information types, abstraction operators, orderings
  algebra/           filter-function constructors and certificates
  function_space/    FS_Gen, four-level canonicalization, dominance pruning
  index/             offline indexes, serialization, exact structural evaluator
  estimation/        shared sample, keep(f,u,v), M-hat / g-hat, measured costs
  planning/          GreedyFilterPlan (Algorithm 2)
  execution/         filter-plan execution, matching order
  verify/            LFTJ_EXT exact-verifier adapter
  cli/               `slap build` and `slap match`
experiments/         E1 drivers (bench_e1, verify_e1, bench_ab) plus the
                     preserved run_e1.py-run_e5.py from the previous release
third_party/sms/     vendored LFTJ_EXT verifier (SMS) headers and libraries
CMakeLists.txt
```

## Requirements

- 64-bit Linux with a C++17 compiler (tested with GCC 13.3)
- CMake ≥ 3.16
- POSIX threads (LFTJ_EXT dependency)
- Python ≥ 3.8 for the experiment drivers (standard library only)
- Memory: ~4 GB for the largest (USPatents) index; the E1-large 10^6-vertex
  indexes need ~300 MB each on disk

The exact verifier is the vendored LFTJ_EXT component of the Subgraph Matching
Study library; its headers and prebuilt static/dynamic libraries are included
under `third_party/sms/`, so no external dependency needs to be installed
besides a compiler and CMake.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

The executable is `build/slap`.

## Data

Graph files use the SUN format:

```
t <num_vertices> <num_edges>
v <vertex_id> <label>
e <u> <v>
...
```

Vertex ids are `0..n-1`; edges are undirected and may be listed in either
orientation.  Extra columns on `v` lines (degree, etc.) are ignored.

The repository ships the experiment data of the previous release under `data/`:

```
data/
  datasets/<DATASET>/data_graph.graph          # real and 50k-synthetic graphs
  E1/queries/<DATASET>/*.graph                 # E1 workload queries
  E1/manifests/<DATASET>.txt                   # one query path per line
  e1_large/sun/<DATASET>/data_graph.graph      # 10^6-vertex synthetic graphs
  e1_large/sun/<DATASET>/queries/*.graph
  E3/, E5/                                     # previous-release data sets
  index/                                       # local indexes (generated)
```

The `.gitignore` of the working copy ignores `data/` so that local indexes and
generated files do not appear as modifications; the experiment data files
listed above remain tracked in the repository.  The `YouTube` and `USPatents` data
graphs are not stored in the repository because of their size; place them under
`data/datasets/<DATASET>/data_graph.graph` to run those E1 datasets.

The E1 workload used by the paper contains the datasets `Yeast`, `WordNet`,
`DBLP`, `YouTube`, `USPatents`, and the synthetic graphs `Syn-Gau`, `Syn-Uni`,
`Syn-Zipf`.

## Quick start

Build an index for one data graph (offline phase):

```bash
mkdir -p data/index
./build/slap build \
    --data data/datasets/Yeast/data_graph.graph \
    -o data/index/Yeast.idx
```

Answer one query (online phase):

```bash
./build/slap match \
    --index data/index/Yeast.idx \
    --data data/datasets/Yeast/data_graph.graph \
    --query data/E1/queries/Yeast/query_size4_001.graph
```

The command prints the generated filter space, the selected plan, the surviving
candidate counts, the matching order, the embedding count, and the per-stage
timings.

Check filter safety by comparing the planned plan with the empty plan:

```bash
./build/slap match \
    --index data/index/Yeast.idx \
    --data data/datasets/Yeast/data_graph.graph \
    --query data/E1/queries/Yeast/query_size4_001.graph \
    --check-safety
```

Batch queries with CSV output:

```bash
./build/slap match \
    --index data/index/Yeast.idx \
    --data data/datasets/Yeast/data_graph.graph \
    --queries-file data/E1/manifests/Yeast.txt \
    --sample-ratio 0.1 --max-plan-length 4 --csv > yeast.csv
```

`--list-filters` prints the constructed non-dominated primitive and composite
filters for a query (`FS_Gen` output) without running the plan.

## Command reference

```
slap build --data <graph> -o <index>
```

```
slap match --index <index> --data <graph> --query <query.graph> [--query ...]
           [--queries-file <list>]
           [--depth D]                  construction depth (default 2)
           [--sample-ratio G]           sampling ratio γ (default 0.1)
           [--sample-cap N]             per-label sample cap (default 512)
           [--max-plan-length K]        plan-length bound K (default 4)
           [--lambda L]                 budget multiplier λ (default 2)
           [--evaluation-budget B]      explicit evaluation budget
           [--pool-cap N]               pool-pruning bound (default 32)
           [--no-pool-pruning]          optimize over the full space
           [--max-radius R]             local-structure extraction radius (2)
           [--pattern-max-vertices V]   structural pattern vertex bound (4)
           [--star-leaves L]            rooted-star leaf bound (3)
           [--output-limit N]           embedding cap (default 1000000; 0=none)
           [--csv]                      CSV rows instead of human-readable output
           [--check-safety]             planned vs empty-plan embedding check
           [--list-filters]             print F_nd and composites, then exit
           [--report-family FILE]       append per-query family/plan statistics
```

The paper's configuration is `--depth 2 --sample-ratio 0.1
--max-plan-length 4 --lambda 2`.

## Output

CSV rows start with `SLAP,` and have the columns

```
template,empty_domain,total_candidates,embeddings,load_us,feature_us,sample_us,
plan_us,filter_us,order_us,verify_us,online_us,backend_us,total_us
```

`online_us = feature_us + sample_us + plan_us + filter_us + order_us +
verify_us` is the paper's Online time (Sec. 5).  It excludes input loading
(`load_us`), index loading, verifier format conversion and candidate
edge-table construction (`backend_us`).

## Citation

```bibtex
@unpublished{slap,
  title  = {SLAP: Safe Filter Optimization for Subgraph Matching},
  author = {Liu, Xueli and Wan, Li and Ge, Jiake and Wang, Xin and
            Wang, Wenjun and Ma, Shuai},
  note   = {Manuscript}
}
```

## Acknowledgements

The exact verifier is the LFTJ_EXT implementation from the Subgraph Matching
Study library, vendored under `third_party/sms/`.

## License

No license file is bundled with this repository.  The code is provided for
academic research use; contact the authors for other uses.
