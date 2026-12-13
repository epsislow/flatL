# Stage958 — DBLM True N-Way Key Tags Posting Cursor Intersection

## Goal

Replace Stage957's single-Key-Tag-atom cursor seed plus full-AST residual check with a direct N-way intersection of every positive indexable Key Tags atom's posting streams, alongside READY JSON equality-index cursors.

## Implementation

- Added `FlatDblmKeyTagAtom` and `flat_dblm_keytag_intersect_indexes_atoms()` to the DBLM runtime interface.
- The planner flattens a Key Tags expression only when its complete AST is an AND tree and every leaf is a supported positive posting-indexable atom: `field exists`, Boolean `field = true`, positive Integer comparison, inclusive Integer `between`, or String exact equality.
- The runtime scans the canonical tag dictionary once and builds one bounded min-heap of DUPSORT posting cursors per atom. A canonical tag ID may participate in more than one atom group; this is required for same-field conjunctions such as `stock >= 20 AND stock <= 30`.
- Each atom group produces a sorted, deduplicated union of its canonical tag-ID posting streams. A leapfrog N-way intersection advances groups below the current maximum primary key until all groups agree.
- Matching primary keys are probed against every READY JSON equality-index cursor with `MDB_GET_BOTH` in the same LMDB snapshot. Primary values are fetched only after all Key Tags groups and all JSON cursors match.
- Working memory is bounded by the atom count and the total posting-stream cap (256 streams); it does not scale with the number of matching primary keys. No candidate arrays or temporary bitmaps are materialized by this path.
- The complete Key Tags AST is still rechecked by the callback as a correctness guard. The normal JSON query verification and selector handling remain authoritative downstream.
- Compound trees containing OR, NOT, Boolean false, `!=`, or any unsupported leaf retain the existing safe planner/fallback. More than 32 Key Tags atoms or more than 256 total matching canonical tag streams also falls back without returning a partial result. Single-atom queries continue to use the Stage956 implementation.

## Telemetry

The direct plan continues to report `mixed_index_cursor_intersection`, reason `key_tag_json_cursor_membership_probes`, and operation strategy `keytag_json_cursor_probe`. `postingKeysRead` counts posting entries consumed across all atom groups; `candidatesBefore` counts unique keys emitted by the Key Tags N-way intersection before JSON probing; `candidatesAfter` counts survivors; `indexProbes` counts JSON cursor membership checks; `temporaryBytes` remains zero.

## Tests

- Updated case #161 to expect the direct cursor plan for two String Key Tags atoms joined by AND.
- Added case #169 with three Key Tags atoms (`active = true`, `stock >= 20`, `stock <= 30`), multiple values for the same field, two JSON equality indexes, primary-key ordering, find/count/explain telemetry, and explicit write-transaction visibility/abort.
- Case #168 continues to validate Stage957's complete-AST behavior and non-indexable NOT sibling fallback.

## Validation

- Native Clang build: PASS.
- Strict GCC syntax validation (`-Wall -Wextra -Werror`): PASS.
- DBLM tests: PASS 168/168 available cases, executed in bounded ranges: #1–77 (76/76), #78 (1/1), #79–120 (42/42), #121–154 (34/34), #155–169 (15/15). Case #6 is absent.
- Emscripten/WASM build/runtime: not run because `emcc` is unavailable; no new source file was added, and the implementation remains in the existing runtime source already listed in `Makefile.wasm`.
