# Stage855 — DBLM LMDB foundation and Emscripten feasibility probe

## Goal

Introduce the `dblm` project roadmap and establish a reproducible technical probe for running the real LMDB engine under Emscripten before integrating the FlatL native module API.

`dbsl` (SQLite) remains independent. `dblm` is the LMDB-backed ordered Key-Value module. This stage does not yet expose `dblm.*` to FlatL programs.

## Confirmed design decisions

- Public module name: `dblm`.
- Native LMDB is the intended engine; do not silently substitute another storage engine.
- Keep `dbsl` and `dblm` separate.
- Values support raw STRING/BYTES at the KV layer. JSON is an application convention and is not required for every record.
- JSON filtering reuses the existing FlatL JSON_QUERY parser/evaluator.
- Query API direction:
  - `dblm.find(db, keysSelector, query, limit, offset)`
  - `dblm.count(db, keysSelector, query)` with full-match count semantics.
- `find()` returns objects containing `key` and decoded JSON `value`.
- `limit` and `offset` are applied while scanning matching keys and evaluating JSON predicates. Stop immediately after collecting the requested page.
- `count()` counts all matches and does not apply pagination.
- Key selection is independent of JSON filtering. Exact/prefix selectors should exploit LMDB key ordering; general wildcard selectors may require scanning a wider key range.
- Explicit transaction APIs, cursors, and task/thread ownership checks are part of the planned public module.
- Read values are borrowed from LMDB's mapped pages and must not escape the lifetime of the read transaction unless copied into FlatL-owned memory.
- Default durability must be safe. `MDB_WRITEMAP` and `MDB_NOSYNC` are not default flags; unsafe durability modes, if ever exposed, require explicit opt-in and documentation.

## Roadmap

### Stage855 — Foundation and Emscripten probe (current)

- Add this roadmap and a portable C smoke probe using the upstream LMDB API.
- Probe environment create/open, write transaction, commit, read transaction, `mdb_get`, cursor traversal, sync, close, reopen, and read-after-reopen.
- Run the same probe natively and under Emscripten MEMFS/Node when the toolchains and upstream sources are available.
- Record whether Emscripten's filesystem implementation provides the mapping, locking, and file semantics required by the actual LMDB build. A successful compile alone is not acceptance.
- Pin and vendor the upstream source plus its required license notices only after choosing the exact upstream revision.

### Stage856 — Native dependency integration

- Vendor the selected upstream LMDB source revision under `external/lmdb/` (`lmdb.h`, `mdb.c`, `midl.h`, `midl.c`, and license/notice files).
- Add optional native build switches consistent with the existing optional-module conventions.
- Verify Linux, Termux, and Windows/MSYS2 builds; preserve platform-specific upstream code and compiler requirements.
- Add a native C-level integration test for environment lifecycle, CRUD, ordering, transactions, cursors, and durability defaults.

### Stage857 — `dblm` native module core

- Register `dblm` independently from `dbsl`.
- Implement environment handles and `open`, `close`, `get`, `set`, `del`, `has`, `sync`, and `count`.
- Support STRING and BYTES without imposing JSON encoding on the KV layer.
- Validate handle types, closed handles, invalid arguments, LMDB return codes, and environment shutdown with active resources.
- Add native documentation and runnable examples.

### Stage858 — Transaction lifecycle and concurrency

- Add explicit begin/commit/abort APIs.
- Bind write transactions to their creating FlatL task and OS worker thread; reject cross-thread use.
- Ensure panic, task termination, cancellation, and runtime shutdown abort outstanding write transactions safely.
- Add read-only transaction concurrency tests and single-writer contention tests.
- Verify cursor and transaction lifetime rules; never retain LMDB-borrowed pointers after transaction completion.

### Stage859 — Cursor and key selector

- Add cursor creation/close and first/last/next/previous/seek/range operations.
- Define selector grammar and escaping precisely.
- Optimize exact keys and literal prefixes with ordered B-Tree seeks; define behavior for arbitrary wildcard positions.
- Test binary keys separately from STRING selectors.

### Stage860 — JSON_QUERY integration

- Reuse the existing JSON_QUERY implementation rather than creating a second query language or parser.
- Implement `dblm.find(db, keysSelector, query, limit, offset)`.
- Decode only candidate JSON values and evaluate predicates during cursor traversal.
- Apply offset to matched records, then materialize at most `limit` results; stop scanning immediately when the page is full.
- Return a list of `{key, value}` objects, with `value` parsed as a FlatL JSON object.
- Define behavior for malformed/non-JSON values (skip or report according to an explicit option/contract; do not silently coerce arbitrary bytes).
- Implement `dblm.count(db, keysSelector, query)` as a full scan of selected keys and count all matching JSON records, without limit/offset.

### Stage861 — Secondary-index groundwork

- Stage879 defines the opt-in secondary-index contract. Stage880 implements the persistent versioned definition catalog (`indexDefine`, `indexDrop`, `indexList`); definitions are not query-ready.
- Add typed scalar encoding, named index DBIs and atomic backfill.
- Integrate index maintenance into every primary write before exposing index reads.
- Keep index encoding, ordering, duplicate handling, and stale-index recovery explicit.
- Do not claim JSON_QUERY predicates are index-accelerated until the planner can prove an applicable index.

### Stage862 — WASM runtime integration

- Integrate the same upstream LMDB engine into Emscripten only if Stage855 proves required mmap/filesystem semantics.
- Test MEMFS behavior, environment lifecycle, runtime restart, persistence/export boundary, and worker/thread requirements.
- Coordinate persistent database assets with FLEditor storage without treating LMDB files as SQLite assets.
- If browser persistence requires an adapter, preserve LMDB semantics and document its boundaries; do not label a non-LMDB fallback as LMDB.

### Stage863 — WASM `dblm` API and parity

- Expose the same FlatL `dblm` API in WASM where the verified backend supports it.
- Add native/WASM parity tests for CRUD, transactions, cursors, selectors, JSON_QUERY, and persistence guarantees.
- Document any unavoidable platform differences explicitly.

## Stage855 acceptance criteria

- Roadmap is committed under `/plans/` and indexed in `plans/README.md`.
- The C probe exercises real LMDB APIs and can be built in native or Emscripten mode from a supplied upstream source directory.
- Probe failure reports the failing LMDB operation and its error text.
- No claim is made that WASM compatibility is proven until the Emscripten probe is actually built and run.

## Current environment limitation

The Stage854 working environment has neither `emcc`/`emcmake` nor an installed LMDB source/header package, and outbound GitHub access is unavailable. Therefore this stage can add the reproducible probe and roadmap, but cannot honestly vendor an upstream snapshot or claim a native/WASM execution result. The next execution with the upstream source and Emscripten toolchain must run the probe before the implementation roadmap advances.

## Stage856 follow-up fix

The default database is selected with `mdb_dbi_open(txn, NULL, 0, &dbi)`. `MDB_dbi` is an integer handle, not a pointer, but it is still necessary to open the default DBI and pass the returned handle to `mdb_put`, `mdb_get`, and cursor APIs; assuming DBI 0 without opening it leaves the transaction DBI slot invalid.


## Later validation and Stage875 integration baseline

- LMDB 0.9.90 is now vendored at `external/lmdb/liblmdb/` with its upstream license and notices.
- The user ran the real Emscripten + Node Stage 870–874 probes successfully, including WRITEMAP commits, advanced transaction behavior, clean-close recovery, forced-process termination, transaction-phase recovery, shared mmap and file locking.
- Stage875 adds the initial FlatL `dblm` Native core and the same LMDB sources to the WASM build manifest. This does not yet complete explicit transactions, cursors, JSON_QUERY selectors, or FLEditor IndexedDB persistence; see `stage875-dblm-native-core.md`.


## Stage876 — Explicit transaction integration

Stage876 adds `dblm.begin(db, mode?)`, `dblm.commit(tx)`, and `dblm.abort(tx)`. Existing `get`, `set`, `del`, `has`, and `count` accept transaction handles as their first argument to participate in the explicit transaction. Read-only snapshots, task/thread ownership, environment reference retention, and VM teardown abort are implemented and covered by focused cases. See `stage876-dblm-transactions.md`. Stage877 adds ordered cursors (`first`, `last`, `next`, `prev`, range `seek`, current key/value access and close), including DB-owned snapshots and cursors borrowed from explicit transactions. Stage878 adds exact/prefix/inclusive-range/all key selectors and JSON_QUERY-backed `find`/filtered `count`; see `stage878-dblm-query-selectors.md`.


## Stage879 — Secondary-index contract

Stage879 specifies the initial opt-in JSON-path secondary-index contract, including scalar type tags, unique/non-unique storage, named DBIs, catalog metadata, atomic backfill, write-transaction consistency, failure behavior and explicit non-goals. It is design-only; Stage880 implemented the catalog and Stage881 implements materialization and write maintenance. See `stage879-dblm-secondary-index-contract.md`.


## Stage880 — Persistent index catalog

Stage880 adds the versioned `__flat_dblm_index_catalog_v1` DBI and Native APIs `dblm.indexDefine`, `dblm.indexDrop` and `dblm.indexList`. Stage881 adds `dblm.indexBuild`, typed scalar index DBIs, atomic backfill/READY publication, and same-transaction index maintenance for primary set/delete. Exact lookup and JSON_QUERY planner acceleration remain deferred. See `stage880-dblm-index-catalog.md` and `stage881-dblm-index-materialization.md`.
