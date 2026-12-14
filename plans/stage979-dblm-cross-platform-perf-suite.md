# Stage979 — DBLM Native + FLEditor WASM Strategy Benchmark Suite

## Goal

Provide a reproducible DBLM performance suite that runs the same FlatL source and deterministic query workload on Native and FLEditor WASM, with result equivalence checks and planner telemetry. Keep it under `test/cases/dblm/` and register it as `categ = "perf"` so normal correctness runs are not slowed down.

## Benchmark coverage

- Primary scan versus JSON secondary-index intersection at 0.1%, 1%, 10%, 49%, 50%, 51%, and 90% selectivity.
- Key Tags dictionary fallback versus READY numeric B-tree range lookup at 0.1%, 1%, 10%, 50%, and 90% selectivity.
- Exact Key Tags hash lookups and posting-stream intersections with JSON equality cursors.
- Numeric B-tree + JSON equality-cursor intersection, including NOT_BUILT dictionary fallback and candidate-budget fallback.
- Uniform, dense, and skewed intersection distributions.
- 2/4/8-index JSON cursor intersection matrix and short/long primary-key workloads.
- Optional storage-scale workload; configurable row counts up to 1M.

## Execution model

- Case #202 lives in `test/cases/dblm/202_perf_strategy_matrix/` and has `suite = "dblm"`, `categ = "perf"`.
- `test/bench/dblm_strategy_suite.sh` orchestrates the strategy benchmarks.
- `test/bench/run_flatl_benchmark.sh` executes each generated source on Native and, when `FLAT_DBLM_PERF_WASM=1`, FLEditor WASM. Each runtime gets a fresh working directory and LMDB environment.
- `test/fleditor/wasm_dblm_perf.mjs` runs source through the actual Emscripten module's `flat_wasm_run_source` entry point.
- Stable `DBLM-RESULT` and `DBLM-METRICS` records are compared across platforms. The benchmark source also asserts expected result counts independently on each runtime.
- `make test-perf` runs Native perf cases. `make test-dblm-perf-cross-platform` builds Native and FLEditor WASM and runs the same suite on both.

## Metrics

- Warm-up runs are separate from measured samples.
- Per-query elapsed time is reported as median and nearest-rank P95 microseconds.
- Index build/backfill times are reported separately from query time.
- `explainAnalyze()` reports chosen strategy, numeric index state/use, fallback reason, postings read, candidates before/after, records evaluated, and `keyTags.temporaryBytes` for temporary candidate-buffer memory.
- No machine-dependent latency thresholds are enforced; exact query results and stable cross-platform planner metrics are checked.

## Workload controls

- `FLAT_DBLM_PERF_ROWS`: 2,000–1,000,000; regular perf-category default is 2,000 to keep routine runs practical. Larger profiles can use 10,000, 100,000, or 1,000,000.
- `FLAT_DBLM_PERF_ROUNDS`: 3–50; default 3.
- `FLAT_DBLM_PERF_SCALE=1` includes the separate storage-scale workload.

## Validation

- Native suite at 2,000 rows and 3 measured rounds: PASS.
- Test case #202 through `bin/run_tests`: PASS.
- DBLM correctness cases #85 and #156–201: PASS 47/47.
- Strict GCC and Clang `-Wall -Wextra -Werror -fsyntax-only` checks for DBLM runtime/module: PASS.
- Shell syntax checks, Node `--check` for both new `.mjs` runners, and `make docs`: PASS.
- 10,000-row full suite was attempted but exceeded the available execution window during the numeric range matrix; no full 10K suite pass is claimed. Larger 100K/1M profiles were not run.
- `emcc` is unavailable in this environment, so FLEditor WASM execution is not claimed. The WASM runner is syntax-checked and the Makefile target is provided for an environment with Emscripten.
