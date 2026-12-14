# Stage975 — DBLM Numeric B-tree + JSON Cursor Intersection

## Goal

Use the READY numeric Key Tags B-tree as the candidate source when a query has one positive signed-int64 range/BETWEEN atom and a complete READY JSON equality-cursor intersection. Previously this direct mixed path streamed ordinary Key Tags dictionary postings and could bypass the numeric B-tree even when it was READY.

## Design

- Keep the numeric index limited to primary-key Key Tags. JSON secondary-index storage and lookup semantics do not change.
- Preserve integer equality on the collision-checked Key Tags hash path.
- For a single integer range/BETWEEN atom, seek the numeric DBI using its field-prefixed signed-order encoding.
- The numeric DBI is ordered by `(field, numeric value, primary key)`, not globally by primary key. Do not feed this stream into the existing primary-key posting merge heap.
- Materialize only the numeric-range primary-key side under the query candidate/byte budget, sort primary keys bytewise, deduplicate multi-value duplicates, then probe every READY JSON equality cursor.
- Fetch the primary record from the same caller LMDB transaction snapshot and re-evaluate the complete Key Tags AST and JSON query before accepting it.
- Split the candidate and temporary numeric-key budgets while both structures coexist. If the numeric candidate buffer exceeds its budget, abandon the direct plan and retain the established safe fallback.
- When the numeric index is disabled, absent, BUILDING, or PAUSED, keep the existing dictionary-posting stream and JSON cursor probes. Multi-atom Key Tags AND trees continue to use the established multi-atom dictionary stream in this stage; telemetry must continue to report the actual numeric-index use accurately.
- Preserve raw numeric posting reads, unique primary-key candidates, JSON index probes, and temporary-memory telemetry.

## Tests

- Extend case #198 to verify READY single-atom numeric range + JSON cursor intersection and dictionary-stream fallback for BUILDING, NOT_FOUND, and DISABLED states.
- Keep a multi-atom READY case to verify the planner still reports numeric state READY but `numericIndexUsed=false` when the current multi-atom executor uses dictionary postings.
- Add case #199 for BETWEEN, strict lower/upper comparisons, duplicate primary keys from multi-valued numeric tags, JSON membership probes, and telemetry counts.
- Run targeted DBLM regressions, native GCC/Clang builds and strict syntax checks; run docs generation. WASM validation is only claimed if the Emscripten toolchain is available and the test is run.

## Non-goals

- No persistent DBI or metadata format changes.
- No new query syntax, JSON index behavior, adaptive selectivity threshold, or numeric index default change.
- No numeric B-tree merge for multi-atom Key Tags intersections or OR-union planning in this stage.
