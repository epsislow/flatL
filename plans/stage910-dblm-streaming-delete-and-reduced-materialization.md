# Stage910 — DBLM streaming delete and reduced materialization

## Goal

Reduce application-side memory used by bulk deletion while preserving exact JSON_QUERY semantics, primary/secondary index consistency, and transaction atomicity.

## Implementation

- Add an internal LMDB write-cursor scan/delete primitive. Its callback decides whether the current primary record is deleted; the backend removes the corresponding READY-index postings and online-rebuild journal state in the same write transaction before advancing the cursor.
- `delPrefixKeys()` and `clear()` use the streaming cursor-delete path directly. They no longer allocate a key array proportional to the number of records.
- `delWhere()` retains the cost-based linear index planner for supported indexed predicates. The matching delete keys are stored in one packed key arena with offset/length descriptors rather than one heap allocation per key.
- Bound the packed deletion-key collector to 64 MiB, including descriptor capacity. If the planner cannot safely materialize its candidate program or the delete-key collector reaches its bound, `delWhere()` evaluates the complete JSON_QUERY predicate while streaming over the primary write cursor.
- The selector and full JSON_QUERY evaluator remain authoritative. All record deletion, READY secondary-index maintenance, and rebuild journaling occur in the caller's single write transaction.
- On callback, LMDB, or index-maintenance failure, the caller aborts the write transaction.

## Query behavior

- The existing single-READY-index equality path in `find()` continues to stream index postings directly into the query evaluator and can stop once the result page is full.
- Multi-index intersections remain bounded candidate-set operations; this stage does not claim that all multi-index query plans are streaming.

## Tests

- Existing DBLM planner-aware deletion tests #91 and #92 remain green.
- New test #93 verifies adjacent prefix deletions do not skip cursor entries, READY indexes remain valid, unsupported-OR `delWhere()` uses the streaming fallback, and `clear()` removes the remaining records without dropping index definitions.
- Full targeted DBLM suite: 92 passed, 0 failed.

## Limits

- Native DBLM tests were run. Browser/WASM runtime validation was not performed in this stage.
- The 64 MiB packed deletion-key bound applies to the indexed-plan collection path. Streaming cursor deletion itself does not allocate an application-side key list proportional to matches.
