# Stage878 — DBLM Key Selectors and JSON_QUERY

## Goal

Add efficient key-range selection and JSON_QUERY filtering to DBLM, reusing FlatL's existing JSON_QUERY implementation.

## Public API

- `dblm.find(dbOrTransaction, keysSelector, query, limit, offset) -> LIST`
  - Returns matching `{key, value}` objects. `key` is a STRING; `value` is parsed JSON (object or array).
  - Offset applies to matching records. Limit is 0–1024; a full page stops the LMDB scan early.
- `dblm.count(dbOrTransaction, keysSelector, query) -> NUMBER`
  - Counts every matching record; no pagination. Each DB record contributes at most one, even if multiple wildcard contexts match.
- Existing `dblm.count(dbOrTransaction) -> NUMBER` remains raw record count.

## Key selector grammar

- `*`: all keys.
- `=literal`: exact key.
- `prefix*`: literal prefix; only one unescaped trailing wildcard marker is allowed.
- `[lower..upper]`: inclusive bytewise range.
- Backslash escapes the next character in literal portions. Selectors are STRING-key selectors; binary keys remain accessible through KV and cursor APIs.
- Exact selectors use `MDB_SET`; prefix/range use `MDB_SET_RANGE`; all-key scans use `MDB_FIRST`. Prefix/range scans stop as soon as the ordered key no longer belongs to the selected interval.

## JSON_QUERY semantics

- The expression parser/evaluator is shared with the existing `json.check/find/count` implementation; DBLM does not introduce another query language.
- Candidate values must parse as JSON objects or arrays. Invalid JSON, arbitrary binary values and scalar JSON values do not match and are skipped.
- The predicate uses JSON_QUERY ANY semantics. A record is returned/counted once if at least one resolved context matches.
- Query plans are compiled once per DBLM operation. Candidate JSON is parsed into temporary FlatL pools so skipped records do not consume the VM's long-lived collection/string pools.
- `find` materializes only the selected page, and stops scanning when the limit is reached.

## Transaction behavior

Both operations accept a DB handle or explicit transaction handle. DB handles use an implicit read transaction; explicit transactions reuse their current snapshot, including uncommitted writes in a write transaction. The internal scan cursor is closed before returning and does not outlive the operation.

## Tests

- `dblm[19]`: prefix filtering, returned key/value objects and skipping malformed values.
- `dblm[20]`: exact, inclusive range and all-key selectors.
- `dblm[21]`: matching-record offset, page limit and zero limit.
- `dblm[22]`: query operations see uncommitted writes in explicit transactions.
- `dblm[23]`: malformed selector rejection.
- `dblm[24]`: invalid JSON_QUERY expression rejection.
- `dblm[25]`: nested wildcard JSON_QUERY behavior and per-record ANY count.
- `dblm[26]`: reversed range rejection.
- `dblm[27]`: backslash-escaped metacharacters in exact and prefix selectors.

## Validation

- Native build: `make -j2 flvm flc run_tests jwt=0 tls=0`.
- Focused query tests: `bin/run_tests 'dblm[1-5,7-27]' -v -e` (26/26 passed). Existing `json[44-50]` regressions passed 7/7.
- Combined DBLM and JSON_QUERY regression tests are run before release.
- Full FlatL suite and actual Emscripten/WASM build are not part of this stage; WASM must be verified by the user's Termux build.

## Not included

Secondary indexes, named DBIs, query planner/index acceleration, a JSON parse error-reporting mode, FLEditor IndexedDB persistence/export, and arbitrary glob patterns.
