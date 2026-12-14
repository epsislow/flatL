# Stage974 — DBLM Numeric Index Planner Observability

## Goal

Make `dblm.explainAnalyze()` report whether integer Key Tags range predicates actually use the ordered numeric B-tree or fall back to the existing dictionary postings, with counters collected during the same execution snapshot.

## Implementation

- Extend the internal numeric range lookup with a state output: DISABLED, NOT_FOUND, BUILDING, PAUSED, or READY. The function still returns `1` for a safe fallback, `0` for an executed numeric lookup, and `-1` for an error.
- Track numeric-range usage, state, fallback, and posting counts in the Key Tags candidate set. Preserve/aggregate telemetry through AND intersections and OR unions.
- Count posting entries visited by both numeric B-tree and dictionary fallback. Report the count before primary-key deduplication and unique candidates after Key Tags planning.
- Add a top-level `keyTags` object to `explainAnalyze()` with `strategy`, `numericIndexUsed`, `numericIndexState`, `postingsRead`, `candidatesBefore`, `candidatesAfter`, and `fallbackReason`.
- Include the inclusive BETWEEN operator in the numeric range planner dispatch. Stage972's numeric range-dispatch condition previously admitted the four comparison operators but excluded the internal BETWEEN opcode, causing BETWEEN to use dictionary fallback even when numeric state was READY. Stage974 corrects this and tests it explicitly.
- When a positive numeric range is present but a direct cross-index cursor plan is selected instead of the numeric range lookup, read the numeric-index state from the same caller snapshot and report `numericIndexUsed = false` with the actual selected stream strategy. This avoids conflating index readiness with actual index use.
- Keep telemetry in-band with the existing explain execution; no second query execution and no public query API changes.

## Tests

Case #198 verifies:
- READY numeric index: BETWEEN uses `numeric_btree_range`, state READY, three posting entries read, three pre-dedup candidates, two unique candidates, and two final matches.
- READY numeric index: strict `>` uses the numeric B-tree and reports its posting/candidate counts.
- READY numeric index with a READY JSON equality index: the direct Key Tags/JSON cursor-stream plan reports that the numeric B-tree was not selected, while a snapshot-local state probe still reports READY.
- Configured but not built numeric index: NOT_FOUND dictionary fallback.
- BUILDING numeric index: range uses `keytag_dictionary_scan`, state BUILDING, and `numeric_index_building` fallback reason with equivalent result counts.
- Disabled numeric index: range uses `keytag_dictionary_scan`, state DISABLED, and `numeric_index_disabled` fallback reason with equivalent result counts.

## Compatibility

- The numeric index remains exclusive to primary-key Key Tags; JSON secondary-index behavior is unchanged.
- The complete Key Tags AST and JSON_QUERY remain authoritative.
- `explainAnalyze()` retains existing fields and adds `keyTags`; no existing field changes meaning.
- No persistent DBI or metadata format changes.
