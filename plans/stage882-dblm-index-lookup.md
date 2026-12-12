# Stage882 — DBLM Exact Secondary-Index Lookup

## Goal

Expose exact-value lookup over Stage881 READY secondary indexes without changing the semantics or planner behavior of `dblm.find` and filtered `dblm.count`.

## Native API

`dblm.indexLookup(dbOrTransaction, name, value, limit?, offset?) -> LIST<STRING>`

- `name` identifies an existing READY index.
- `value` must be STRING, NUMBER or BOOL and is encoded with the exact same type tag and canonical representation used by index build and write maintenance.
- `limit` defaults to 1024 and cannot exceed `FLAT_LIST_MAX_ELEMS`; `offset` defaults to zero. Both are non-negative integers.
- Returns original primary-key bytes as FlatL STRING values, copied before the LMDB cursor/snapshot is released.
- Missing and not-ready definitions fail with `dblm.index.not_found` and `dblm.index.not_ready` respectively; a READY definition without its cached named DBI fails closed with `dblm.index.dbi_missing`. Non-scalar query values fail with `dblm.indexLookup.value`.

## Storage behavior

- A unique index uses `mdb_get`-equivalent exact key semantics and returns at most one primary key.
- A non-unique `MDB_DUPSORT` index uses exact `MDB_SET` positioning and `MDB_NEXT_DUP` traversal. Duplicate primary keys are returned in LMDB bytewise duplicate order.
- Offset applies to matching duplicate entries; limit bounds the returned page. A zero limit validates the definition and READY state, then returns an empty list without opening an index cursor.
- The process-wide cached DBI handle is reused; lookup does not open or close named DBIs on each call.

## Transaction behavior

- Both DB handles and explicit transaction handles are accepted.
- A DB handle creates a short-lived read-only transaction.
- An explicit read or write transaction supplies its own snapshot. A write transaction can look up entries it has changed but not yet committed; another DB-handle lookup continues to see the last committed snapshot.
- No schema changes or writes occur during lookup.

## Tests

- #40 non-unique STRING lookup, deterministic order, offset/limit, empty results, zero limit and an empty STRING key.
- #41 STRING/NUMBER/BOOL type distinction and non-unique boolean results.
- #42 explicit write transaction sees its uncommitted index changes while a DB-handle reader sees the prior committed snapshot; commit publishes the new index value.
- #43 definition without READY state is rejected.
- #44 READY index lookup survives close/reopen.
- #45 missing index returns the stable not-found error.
- #46 NULL query value is rejected.
- #47 an explicit read transaction retains its old index snapshot across a later committed writer.

## Non-goals

- No automatic JSON_QUERY planner acceleration; `dblm.find` and filtered `dblm.count` remain primary-key scans.
- No range/prefix comparisons, sorting by indexed scalar value, array/multi-value or compound indexes.
- No online rebuild, background maintenance or FLEditor IndexedDB persistence changes.

## Validation

- Native build: `make -j2 flvm flc run_tests jwt=0 tls=0` — PASS.
- DBLM focused regression: `bin/run_tests 'dblm[1-5,7-47]' -v -e` — PASS 46/46 (the pre-existing test #6 remains excluded from the selected range).
- JSON_QUERY regression: `bin/run_tests 'json[44-50]' -v -e` — PASS 7/7.
- Documentation generation: `make docs jwt=0 tls=0` — PASS, 89 sections.
- Host compiler Emscripten-conditional syntax check for `flat_dblm_runtime.c`, `mod_dblm.c` and `mod_json_query.c` — PASS.
- `make -n fleditor-wasm jwt=0 tls=0` confirms the DBLM sources are present in the WASM source manifest. An actual Emscripten build was not run because `emcc` is unavailable in this environment.
- Full FlatL suites were intentionally not run.
