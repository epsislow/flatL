# Stage906 — DBLM EXPLAIN ANALYZE

## Goal

Add `dblm.explainAnalyze(dbOrTransaction, keysSelector, query)` as the execution-aware companion to `dblm.explain()`. The API returns one JSON object only; it never returns matching records or primary keys.

## Result contract

The result retains the planner summary and adds:

- `rootSlot`: final candidate slot, or `-1` when there is no indexed candidate plan;
- `actualCount`: final number of records matching the full JSON_QUERY evaluator;
- `operations[].actualCount`: measured candidate cardinality for each executed operation;
- `execution`: `elapsedUs`, `recordsFetched`, `recordsEvaluated`, `recordsMatched`, and `fallback`.

For `index_scan`, operation `actualCount` is the number of posting keys materialized. For `union` and `intersection`, it is the number of distinct candidate keys produced in that output slot. `left` and `right` identify the input slots and `slot` identifies the output slot. `estimate` remains the planner estimate, allowing direct estimate/actual comparison.

`recordsFetched` counts primary records fetched for candidate verification or visited by a primary scan. `recordsEvaluated` counts full JSON_QUERY evaluator invocations. `recordsMatched` is the final result cardinality. A primary scan selected normally is not a fallback; `fallback` is true only when an indexed candidate program is abandoned during execution.

## Implementation

- Registered the public `dblm.explainAnalyze()` Native API.
- Reuses the existing linear candidate executor and captures per-slot materialized cardinalities without executing the query a second time. The plan and execution share one read snapshot (or the caller’s explicit transaction snapshot).
- Executes final JSON_QUERY verification once and counts fetched, evaluated and matched records.
- Returns an empty operation list and `rootSlot = -1` for normal primary-scan plans.
- Leaves `dblm.explain()`, `dblm.find()` and `dblm.count()` behavior unchanged.
- Documents the JSON schema and adds a runnable example.

## Tests

- Test #85 validates `(A OR B) AND (C OR D)`, operation dependencies, estimates versus actual candidate counts, final matched count, and execution metrics.
- Test #85 also validates the ordinary primary-scan path, including `rootSlot = -1`, empty operations, full scan counters, and `fallback = false`.
- Focused regressions: `bin/run_tests 'dblm[71,84-85]' -v` — PASS 3/3.
- A broader DBLM suite run was started but exceeded the available command time limit; no full-suite pass is claimed here.
