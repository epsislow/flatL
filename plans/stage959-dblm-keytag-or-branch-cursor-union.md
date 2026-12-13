# Stage959 – DBLM Key Tags OR Branch Cursor Union

## Goal

Extend the Stage958 direct cursor path to safe Key Tags expressions whose root is an `OR`. Each disjunct is planned independently as a complete positive Key Tags posting intersection combined with all eligible READY JSON equality-index cursors. The branch results are then combined into one primary-key-ordered, duplicate-free union.

## Implementation

- Flatten a root `OR` tree into its disjunct branch roots, preserving each branch AST.
- Reuse the Stage956–958 Key Tags + JSON cursor executor for each branch. Pure positive AND branches can use the full N-way Key Tags posting intersection; a single supported positive atom can use the existing single-atom cursor path.
- Require every disjunct to produce a complete direct cursor plan. If any branch is unsupported, lacks a complete READY JSON equality-index intersection, exceeds candidate or memory budgets, or otherwise cannot safely use the cursor path, discard partial results and retain the established planner/scan fallback.
- Merge the individually sorted branch candidate sets using a linear two-way sorted union. Duplicate primary keys shared by multiple branches are emitted once; no post-merge sort is needed.
- Bound the union by the configured candidate and memory budgets. Account for live branch buffers and the merged output during the merge; report peak temporary memory.
- Recheck each branch's complete Key Tags AST during branch cursor execution. The existing downstream JSON query and selector checks remain authoritative.
- Report strategy `keytag_json_cursor_union` under the existing `mixed_index_cursor_intersection` plan and `key_tag_json_cursor_membership_probes` reason. `candidatesBefore` is the sum of unique Key Tags candidates emitted by each branch before JSON membership filtering; `candidatesAfter` is the deduplicated final union size.

## Semantics and fallback

- Supports root OR expressions with disjuncts independently consisting of supported positive atoms or pure AND trees of supported positive atoms: `field exists`, Boolean `field = true`, positive Integer comparisons, inclusive Integer `between`, and String exact equality.
- Every branch must also have a complete pure-AND READY JSON equality-index cursor plan.
- NOT, `!=`, Boolean false, unsupported atoms, nested OR inside an AND branch, missing/unready JSON indexes, and budget/stream-cap overflow use the existing safe fallback. No partial branch results are exposed.
- `find`, `count`, and `delWhere` retain exact results and primary-key ordering. Explicit transaction snapshots are respected.

## Tests

- Added DBLM case #170 for two independent three-atom/ two-atom Key Tags branches, two JSON equality indexes, overlap deduplication, primary-key ordering, find/count, explain telemetry, unsupported-branch fallback, explicit write transaction visibility/abort, and `delWhere` index maintenance.
- Updated case #162 to assert the newly optimized balanced Key Tags OR plan and its union telemetry.
- Adjusted case #160 to continue testing the sparse binary-probe strategy using an AND expression with an unsupported NOT sibling, so the test still targets its original optimization rather than the new OR path.

## Validation

- Native build: `make flvm CC=clang -j2`.
- DBLM cases #1–#5, #7–#82 and #83–#170 are exercised through `bin/run_tests`; case #6 is absent in this repository snapshot.
- WASM build/runtime is not claimed unless separately run with Emscripten.
