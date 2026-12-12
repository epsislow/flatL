# Stage883 — DBLM JSON_QUERY Secondary-Index Planner

## Goal

Use existing READY scalar secondary indexes to narrow the candidate set for compatible `dblm.find` and filtered `dblm.count` JSON_QUERY expressions, while preserving the original JSON_QUERY evaluator as the authority for result matching.

## Planner recognition

- Recognize `JN_CMP` equality predicates (`=`) whose path consists only of direct object-property segments.
- Supported constants are STRING, NUMBER and BOOL, encoded with the same type tags and canonical numeric representation as index build/write maintenance.
- A candidate predicate may be selected only when reachable through AND nodes. The recognizer does not descend through OR or NOT, because a single index would not represent a complete candidate set there.
- For a conjunction containing multiple usable equalities, the first usable equality in AST traversal order is selected.
- Resolve the predicate path to a matching READY index definition. If no matching index is found, use the primary scan.

## Execution and semantics

- Traverse exact-value index duplicates in primary-key byte order.
- Read each candidate's primary value within the same LMDB transaction snapshot as the index cursor; do not perform a second independent read transaction.
- Apply the original key selector to index candidates, then run the complete original JSON_QUERY plan against each primary value.
- Apply `find` offset/limit only after selector and full-query matching. Filtered `count` counts each matching primary record once.
- Support DB and explicit transaction handles, including uncommitted primary/index changes in write transactions.
- Fall back to the existing primary-key scan for OR-only, NOT-only, wildcard/array paths, non-equality operators, unsupported constants, missing indexes, and unavailable/stale index metadata.

## Non-goals

- No index intersection or union across multiple predicates.
- No range, prefix, sorting, array/multi-value or compound index planning.
- No change to JSON_QUERY expression syntax or evaluator semantics.
- No acceleration for unsupported expressions; primary scan remains the correctness fallback.

## Tests

- #48 indexed STRING equality combined with another AND predicate, key prefix selector, `find` and filtered `count`.
- #49 typed NUMBER and BOOL equality.
- #50 OR and wildcard queries fall back and preserve full-scan results.
- #51 offset/limit apply after selector and full-query filtering over indexed candidates.
- #52 explicit write transaction planner sees uncommitted index/primary changes while DB-handle query sees committed state.
- #53 compare `find`/`count` results before and after READY index materialization to verify scan/index equivalence.

## Validation

- Native build and focused DBLM regressions recorded in the Stage883 delivery summary.


## Validation

- `make -j2 flvm flc run_tests jwt=0 tls=0` — PASS.
- Focused DBLM regression `bin/run_tests 'dblm[1-5,7-53]' -v -e` — PASS 52/52 (pre-existing test #6 excluded).
- JSON_QUERY regression `bin/run_tests 'json[44-50]' -v -e` — PASS 7/7.
- `make docs jwt=0 tls=0` — PASS, 89 sections.
- Runnable example `examples/dblm/08_query_index_planner.fl` compiled and executed — PASS.
- Host compiler Emscripten-conditional syntax check for `flat_dblm_runtime.c`, `mod_dblm.c` and `mod_json_query.c` — PASS.
- `make -n fleditor-wasm jwt=0 tls=0` confirms DBLM runtime/module sources in the WASM source manifest. An actual Emscripten build was not run because `emcc` is unavailable in this environment.
- Full FlatL suites were intentionally not run.
