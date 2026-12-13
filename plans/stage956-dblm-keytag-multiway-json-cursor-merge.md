# Stage956 — DBLM Key Tags Multi-Way JSON Cursor Merge

## Goal

Extend Stage955's direct Key Tags-to-JSON cursor membership path beyond a single exact String tag ID. A positive Key Tags atom may match multiple canonical tag IDs, and one primary key may carry multiple matching tags for the same field. Stage956 merges those posting streams in primary-key order, deduplicates primary keys, and probes the JSON equality-index cursors without materializing either candidate set.

## Supported Key Tags atoms

The direct mixed-index path accepts one positive atom as the complete Key Tags expression:

- `field exists` (all stored tag types for the field)
- `field = true` (Boolean true)
- Integer `=`, `>`, `>=`, `<`, `<=`
- Inclusive Integer `between low and high`
- String exact equality (`field = "value"`)

Boolean false, `!=`, NOT, OR, and compound Key Tags expressions are not sent through this direct path. They retain the existing Stage952/Stage955 planner or scan fallback. The JSON side must still lower to a pure AND tree of READY scalar equality-index scans.

## Implementation

- Added `flat_dblm_keytag_intersect_indexes_atom()`; it enumerates canonical tag records matching the typed atom and opens one DUPSORT posting cursor for each matching tag ID.
- Merges the sorted primary-key duplicate streams with a bounded min-heap. Every primary key is emitted once even if it appears in several matching tag postings.
- The merge is bounded to 256 matching tag streams. If the atom resolves to more streams, the primitive returns the planner-fallback result without returning partial candidates.
- Each unique Key Tags candidate is checked with `MDB_GET_BOTH` against every READY JSON equality-index cursor in the same LMDB transaction snapshot. Primary values are fetched only after all index probes succeed.
- `explainAnalyze()` reports the existing `keytag_json_cursor_probe` strategy. `postingKeysRead` counts posting entries consumed, `candidatesBefore` counts unique keys in the Key Tags union before JSON filtering, `candidatesAfter` counts retained intersection candidates, and `indexProbes` counts JSON membership checks. `temporaryBytes` remains zero for the posting merge itself.
- Query candidate and memory caps remain enforced by the existing result collector. On cap overflow, the direct path is abandoned and the existing safe fallback is used.

## Tests

- Case #167 covers `exists`, integer `between`, integer `>=`, multiple matching tag IDs, duplicate primary keys across tag streams, primary-key ordering, `find()`, filtered `count()`, `explainAnalyze()`, and explicit write-transaction visibility/abort.
- Cases #158 and #165 retain Stage955 exact String and multi-JSON-index coverage.
- Case #166 retains candidate-budget fallback coverage.

## Validation

- DBLM suite: 166/166 available cases pass (case #6 is absent); case #78 is run separately because the concurrent-first-open test is slow in this environment.
- Native Clang build: pass; vendored LMDB emits its existing unused-parameter warning at `mdb.c:6583`.
- Strict GCC syntax validation and documentation generation are run for the archive.
- WASM build/runtime not run if `emcc` is unavailable; `flat_dblm_runtime.c` is already part of the existing WASM DBLM source list.
