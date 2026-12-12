# Stage911 — DBLM planner/scan benchmark and FLEditor DBLM manifest

## Scope

1. Register the three DBLM practical-workflow assets in the FLEditor examples manifest: `dblm/21_practical_workflow.fl`, `dblm/products.jsonl`, and `dblm/README.MD`.
2. Add a manifest regression assertion so the DBLM workflow cannot silently disappear from the FLEditor example picker again.
3. Add an informational benchmark comparing DBLM's cost-based multi-index plan with a logically equivalent primary scan at 1%, 10%, 50%, and 90% selectivity.

## Benchmark design

Each generated record has two indexed predicate fields (`status`, `zone`) and two mirror fields (`mirror`, `mirror_zone`) with identical values. The indexed query and mirror-field query therefore return the same records, but only the first can use READY secondary indexes. `dblm.explainAnalyze()` supplies elapsed microseconds, records fetched, records evaluated, and match counts. A result-count mismatch fails the benchmark. Optional `dblm_trace=1` builds expose planner temporary-memory estimates via `DBLM-INTERSECTION`; these estimates are not process RSS.

The benchmark is informational, with no machine-specific timing thresholds. Default dataset: 4,096 records; supported row and round counts are configurable through environment variables.

## Validation

- FLEditor manifest smoke test checks each DBLM asset exists and all three are registered.
- Run the new perf case through `bin/run_tests` after building the runtime.
- Run targeted FLEditor examples smoke test.
- Run the DBLM functional suite to guard against planner/query behavior changes.
