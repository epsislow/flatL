# Stage912 — DBLM resource-limits audit and planner benchmark investigation

## Goals

1. Audit DBLM for explicit and implicit resource limits that can constrain large databases or large queries.
2. Record each limit's location, unit, scope, default, enforcement point, failure/fallback behavior, and whether it is public/configurable.
3. Investigate the Stage911 planner-vs-primary-scan benchmark report where the generated 50% workload has 2,048 candidates per indexed predicate but `explainAnalyze()` reports zero final matches for both indexed and primary-scan queries, followed by `Aborted`.
4. Do not silently increase or remove limits before their purpose, safety role, and downstream constraints are understood.

## Resource-limits audit scope

Inspect at least:

- Linear query planner: candidate cardinality caps, candidate-set/arena byte budgets, per-slot and total live-memory accounting, operation/plan-count limits, and fallback conditions.
- `find`, filtered `count`, `delWhere`, `delPrefixKeys`, and `clear`: pagination/materialization limits, delete-key collector caps, streaming paths, and transaction scope.
- JSON_QUERY: query input length, parser/node/depth limits, evaluator recursion/depth, and JSON document size/complexity constraints.
- Indexes: maximum index definitions, key/path/name lengths, posting cardinality and posting-key representation limits, and online rebuild/journal limits.
- LMDB integration: map size configuration/defaults, DBI limits, transaction/snapshot lifetime, cursor constraints, and platform-specific size/address-space limits.
- EXPLAIN/EXPLAIN ANALYZE and diagnostics: fixed buffers, operation arrays, serialization limits, and instrumentation overhead.
- Import and storage paths: value/key length limits, bulk loading behavior, and any limits in native/WASM storage adapters.

## Required audit output

Produce a categorized inventory with:

- Symbol/file and exact enforcement point.
- Current value and unit (or state that it is implementation/platform-defined).
- What operation is affected.
- Observable behavior when reached: error, fallback, truncation, or process/platform failure.
- Whether it is a correctness/safety guard or merely a current implementation budget.
- Recommended disposition: retain, make configurable, replace with streaming, replace with spill-to-disk, or document as platform limit.

Do not infer that a database-size limit exists merely because a query-planner memory budget exists. Keep database capacity, per-query working memory, and transaction/snapshot lifetime as separate categories.

## Benchmark investigation

The Stage911 benchmark creates `ROWS` records with `status`/`zone` and equivalent unindexed `mirror`/`mirror_zone` fields. At 50% selectivity with 4,096 rows, the expected match count is 2,048. The reported indexed and primary plans each showed 2,048 records fetched/evaluated (and indexed intersection candidate cardinality 2,048), but `actualCount` and `execution.recordsMatched` were zero for both plans; the process then printed `Aborted`.

Investigate separately:

1. Whether generated JSON values and keys are exactly as intended for every selectivity.
2. Whether `dblm.count()` and `dblm.find()` return the expected 2,048 matches for both indexed and mirror-field predicates on the same generated database.
3. Whether `flat_json_query_match()` returns the expected result for records retrieved through the candidate keys and through a primary scan.
4. Whether `explainAnalyze()` is responsible for the discrepancy, or whether the underlying generated query/data is invalid.
5. Where `Aborted` occurs: assertion, `dblm.close()`, VM shutdown, LMDB cleanup, or another failure. Capture the first panic/abort diagnostic rather than treating the final word as sufficient evidence.
6. Add regression coverage for 1%, 10%, 50%, and 90% selectivity, asserting the known expected match count (`floor(rows * pct / 100)`) for both paths, in addition to plan names and equality between paths.

The benchmark must fail loudly with a useful diagnostic if either path's match count differs from the expected count. Equal zero counts must never be accepted as a valid benchmark result.

## Design direction after audit

Evaluate the following, in order, rather than applying a blanket increase to fixed constants:

1. Configurable per-database or per-query resource budgets with conservative defaults and explicit upper-bound/overflow validation.
2. Streaming execution for operations that do not require complete candidate materialization.
3. Bounded temporary spill storage for large union/intersection candidate sets when streaming is not practical.
4. Clear and observable fallback/error behavior when a resource budget is reached.
5. Documentation of LMDB and platform capacity limits separately from DBLM planner working-memory limits.

No public API or default limit changes are authorized by this audit plan alone. Those decisions follow from the audit findings and a separate design review.

## Validation expectations

- Run focused DBLM tests through `bin/run_tests`; do not run the full project suite by default.
- Add and run targeted benchmark regression tests for all four selectivities.
- Confirm both result correctness and clean database/runtime shutdown; no `Aborted` output.
- Preserve Native and WASM compatibility considerations in any proposed configuration API.


## Stage913 benchmark follow-up

The Stage911 benchmark's equality-only assertion was insufficient: two incorrect zero counts could compare equal, and the script asserted before printing its diagnostic output. Stage913 adds independent checks against the generated expected hit count for both `explainAnalyze()` results, both `execution.recordsMatched` values, and both `dblm.count()` paths. It prints all six values before assertions so a mismatch is diagnosable. The resource-limits audit remains outstanding and is not considered completed by this benchmark fix.


## Stage914 follow-up — JSON_QUERY allocation pressure

The Termux benchmark abort was localized by GDB to Android Scudo allocation from `jq_path_values()` during `flat_json_query_match()` in the primary scan. Stage914 replaces per-evaluation maximum-sized path-value arrays with small, geometrically growing arrays capped at the existing `JQ_MAX_VALUES`. A nested wildcard regression test covers growth beyond the initial capacity. The user reports six benchmark executions across two batches without another abort. This is practical evidence for the mitigation, not proof of the exact allocator-level trigger. The broader resource-limits audit remains open.

## Stage915 audit outcome

Stage915 completes the source inventory and separates storage capacity, per-query working memory, JSON/value representation limits, and transaction/snapshot lifetime. The audit identifies two P0 items for follow-up: DBLM does not configure LMDB map size (the bundled LMDB default for a new environment is 1 MiB), and JSON_QUERY silently truncates wildcard expansion at 1,024 values. It also identifies missing byte-budget parity in legacy indexed intersection/union and an online-rebuild delta journal without a separate byte budget. See `plans/stage915-dblm-resource-limits-audit.md` for the categorized inventory, observed behavior, and recommended dispositions.

No runtime behavior or public API was changed in Stage915. The audit does not authorize a blanket limit increase or automatic LMDB map growth. Each P0/P1 item requires a separate design/implementation stage.
