# Stage885 — DBLM Selectivity-Aware Index Planning

## Goal

Reduce temporary candidate materialization for JSON_QUERY expressions that have multiple compatible READY scalar equality indexes.

## Implementation

- Added `flat_dblm_index_estimate()`, which seeks an encoded equality key in a READY secondary DBI and obtains its duplicate cardinality with `mdb_cursor_count()`.
- The estimate reads no primary records and runs inside the same LMDB transaction snapshot as catalog inspection and subsequent index lookups.
- The planner estimates all selected indexes when two or more are available, then sorts them by ascending cardinality before intersection. Sorting uses bounded fixed-size arrays (maximum eight entries), with no heap allocation for the ordering step.
- Unique indexes naturally provide a cardinality of zero or one.
- The single-index streaming path skips estimation and remains unchanged.
- If an estimate cannot be safely obtained, the planner abandons optimization and uses the existing primary-key scan.
- Full JSON_QUERY evaluation, selector semantics, bytewise result ordering, pagination, and explicit transaction snapshots remain authoritative.

## Tests

- #59: multiple indexes with different selectivities preserve AND semantics and result order.
- #60: zero-cardinality index estimate produces an empty result.
- #61: estimates and intersection observe one explicit write-transaction snapshot.
- #62: unique index participates correctly in selectivity ordering.

## Validation\n\n- Focused DBLM suite `dblm[1-5,7-62]`: 61/61 PASS.\n- JSON_QUERY regression suite `json[44-50]`: 7/7 PASS.\n- Native build (`flvm`, `flc`, `run_tests`): PASS.\n- Documentation generation: PASS, 89 sections.\n- Emscripten conditional host syntax validation and source-manifest checks are required; a real Emscripten build was not available in this environment.\n\n## Limits

- Estimates are exact equality-key duplicate counts, not table-wide statistical histograms.
- No range, prefix, or compound-key selectivity estimates.
- Maximum eight candidate indexes and existing 262,144-candidate intersection memory cap remain unchanged.
