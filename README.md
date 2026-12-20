# Relational Query Engine

An in-memory relational query engine in C++20 that runs table scan, filter, projection, and inner equijoins — nested-loop and hash — then checks both join algorithms against an independent SQLite oracle on synthetic workloads.

```
  left table                 right table
      │                          │
   scan/filter                scan/filter
      │                          │
      └──────── equijoin ────────┘
         nested-loop  or  hash
                   │
               project
                   │
              result table
                   │
         compare multiset ↔ SQLite
```

## Prerequisites

- C++20 compiler (Apple Clang 14+ or GCC 12+ / Clang 14+)
- CMake ≥ 3.20
- SQLite 3 development headers and library (Homebrew `sqlite` on macOS, `libsqlite3-dev` on Debian/Ubuntu)

macOS (Homebrew):

```bash
brew install cmake sqlite
export PATH="/opt/homebrew/bin:$PATH"
```

## Quickstart

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix sqlite)"
cmake --build build -j
./build/rqe_demo
./build/rqe_correctness
ctest --test-dir build --output-on-failure
```

On Linux, omit `-DCMAKE_PREFIX_PATH=...` when `libsqlite3-dev` is installed system-wide.

Useful `--help` on every tool: `rqe_demo`, `rqe_correctness`, `rqe_benchmark`.

Choose a join algorithm:

```bash
./build/rqe_demo --algo nested_loop
./build/rqe_demo --algo hash
```

## Example: identical rows from both joins

Hand-built many-to-many input (repeated key `7` on both sides). After `filter(left.payload >= 100)` and `equijoin(id)`, both algorithms emit the same four projected rows:

| l_id | l_payload | r_id | r_payload |
| ---: | --------: | ---: | --------: |
| 7 | 100 | 7 | 300 |
| 7 | 100 | 7 | 301 |
| 7 | 101 | 7 | 300 |
| 7 | 101 | 7 | 301 |

Hash join always builds on the **right** input and probes with the left. Output order is unspecified across algorithms; equality is checked as a typed multiset.

## Correctness

`rqe_correctness` loads the same synthetic rows into a fresh in-memory SQLite database and compares complete projected tuples and multiplicities (not just counts).

- **24 workloads**: 4 sizes `{100,500,1000,2000}` × 3 selectivities `{0.25,0.5,1.0}` × 2 key distributions `{uniform, skewed}` — each validated for **both** nested-loop and hash.
- Skewed distribution: 20% of rows use hot key `0`; remaining keys are uniform in `1 .. domain-1`.
- Targeted edge cases (empty sides, no matches, many-to-many, projection duplicates, filter boundaries, invalid inputs, handwritten expected rows) plus an oracle self-check that flags a deliberately dropped duplicate.

`ctest` is the single test entry point (operators unit test, full SQLite matrix, benchmark smoke).

## Benchmark

Headline case (Release, measured on this machine):

| Item | Value |
| --- | --- |
| Inputs | 10,000 × 10,000 rows, uniform keys, `key_domain=5000`, seed `20260314` |
| Plan | `filter(left.payload < 1000)` → equijoin(`id`) → project |
| Output cardinality | 20,417 rows (checked vs SQLite before timing) |
| Timed region | `equijoin` + `project` only; **includes** hash-table construction; excludes fixture generation, SQLite, I/O, formatting |
| Trials | 3 warmups, then **20** measured trials per algorithm (alternating order) |
| Build | Apple Clang 21.0.0, `CMAKE_BUILD_TYPE=Release`, macOS 27.0, Apple M2, 8 GB RAM |
| Nested-loop median | **73.32 ms** (min 72.58, max 144.47) |
| Hash median | **1.262 ms** (min 1.219, max 1.376) |
| Speedup (NLJ / hash, unrounded medians) | **58.1×** |

Raw per-trial samples: [`results/benchmark_results.txt`](results/benchmark_results.txt).

```bash
./build/rqe_benchmark --trials 20 --warmups 3 --output results/benchmark_results.txt
```

CI runs `--smoke` only (format + small trial); it does **not** enforce timing thresholds.

### When nested loop can compete

Nested loop can be competitive for tiny inputs, very selective filters that shrink one side, or when hash-table build and random bucket probes dominate a short join. Hash join pays auxiliary memory proportional to the build (right) side and shines when both sides are large and the key domain does not explode output cardinality. High key skew inflates bucket chains and output size for both algorithms; it does not change asymptotic nested-loop cost (`|L|·|R|` comparisons) but increases hash probe work and materialization.

Expected complexity (matching this implementation): nested loop `Θ(|L|·|R|)` comparisons; hash join expected `Θ(|L|+|R|+|out|)` with build memory on the right side. Both materialize the full output.

## Limits

- Integer columns only; no NULLs, outer joins, SQL parsing, or persisted tables.
- Workload configs that estimate an unsafe output cardinality fail with `ConfigError`.
- Intermediate rows are **copied** into new tables (no dangling references across operators).

## Layout

| Path | Role |
| --- | --- |
| `include/rqe/` | Engine headers (schema, table, operators, plan, workload, SQLite oracle) |
| `src/tools/` | `rqe_demo`, `rqe_correctness`, `rqe_benchmark` |
| `tests/` | Focused operator unit test |
| `results/` | Measured benchmark samples |
| `docs/design-notes.md` | Schema / operator / oracle notes |
| `DEPENDENCIES.md` | Third-party dependency licenses |

## License

No license file is included until one is explicitly approved for this repository.
