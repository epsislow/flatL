# Stage908 — DBLM planner-aware bulk delete

## Goal

Integrate `dblm.delWhere(db, keysSelector, query)` with the existing cost-based linear query planner without changing the public API or deletion semantics.

## Execution design

- Begin one LMDB write transaction before planning.
- Use that transaction for index catalog inspection, posting cardinality estimates, candidate materialization, primary-record reads, and deletion. Planning and mutation therefore observe one consistent snapshot.
- Reuse the Stage905 linear plan lowering and executor: `index_scan`, `union`, and `intersection`.
- Apply the original key selector to candidates and run the complete JSON_QUERY evaluator against every candidate primary value. Indexes only produce safe candidate supersets; they never replace final predicate evaluation.
- Collect candidate primary keys before deleting any of them, so index posting cursors are not invalidated by mutation during traversal.
- Delete each selected key through the normal `flat_dblm_del()` path, preserving atomic READY-index maintenance.
- If no complete safe candidate plan exists, or bounded candidate materialization cannot complete, discard partial candidates and collect matches with a primary scan in the same write transaction.
- Any evaluation, allocation, LMDB, or deletion failure aborts the transaction. No partial primary/index changes are committed.

## Public API

Unchanged:

`dblm.delWhere(db, keysSelector, query) -> NUMBER`

Returns the number of records actually deleted.

## Tests

- `dblm#91`: nested `(A OR B) AND (C OR D)` lowering, union/intersection candidate execution, selector isolation, exact delete count, and READY secondary-index consistency.
- `dblm#92`: indexed AND candidate with a residual unsupported predicate, plus unsupported OR fallback requiring a primary scan; verifies exact results and index consistency.
- Re-run `dblm#86-90` to protect bulk-delete and clear/reset behavior.

## Deferred

Do not add Native or FLEditor examples in Stage908. Stage909 is reserved for practical examples after the user confirms API stability.
