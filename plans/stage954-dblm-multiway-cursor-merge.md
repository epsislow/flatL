# Stage954 — DBLM Multi-Way Cursor Merge

## Goal

Extend Stage953's direct two-cursor merge to pure AND plans containing three or more READY JSON scalar equality indexes, retaining the no-candidate-materialization property.

## Implementation

- Added `flat_dblm_index_intersect_many()` with one LMDB duplicate-posting cursor per input index, all opened in the same caller transaction or one owned read snapshot.
- The merge selects the maximum current primary key and advances every cursor below it. A match is emitted only when all cursor values are bytewise equal. The algorithm preserves primary-key order and terminates when any cursor is exhausted or the callback requests early stop.
- The planner flattens only pure intersection trees whose leaves are READY JSON equality index scans. OR, Key Tags nodes, and mixed composite operations retain the existing bounded executor.
- The path is independent of `queryMaxCandidates`; working memory is O(number of index cursors), rather than O(number of candidate records).
- `find()` and filtered `count()` use the common cursor path, preserving selector checks, residual JSON evaluation, offset/limit, and explicit transaction snapshots.
- `explainAnalyze()` reports `cursor_streaming_intersection` for two inputs and `cursor_streaming_multiway_intersection` for three or more. Leaf operations report `strategy="cursor_input"` and per-cursor `cursorReads`; the root reports `cursor_merge` or `multiway_cursor_merge` and `mergeSteps`.

## Tests

- Case #163 continues to cover two-cursor behavior and now verifies cursor read/merge telemetry.
- Case #164 covers three indexes, ordering, offset/limit, zero matches, count, candidate cap of one, explain telemetry, and uncommitted writes in an explicit transaction.

## Validation

- DBLM suite: 163/163 available cases pass (case #6 is absent).
- Native Clang build: pass; vendored LMDB emits its existing unused-parameter warning at `mdb.c:6583`.
- Strict GCC syntax validation and docs generation are run as part of the archive build.
- WASM build/runtime not run because `emcc` is unavailable in this environment.
