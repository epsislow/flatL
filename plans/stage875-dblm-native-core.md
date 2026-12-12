# Stage 875 — DBLM Native core and shared LMDB environments

## Goal

Begin the FlatL `dblm` module integration on the current repository baseline. Keep `dblm` independent from `dbsl` and use the real vendored LMDB engine at `external/lmdb/liblmdb/` for Native and WASM builds.

## Implemented API slice

- `dblm.open(path)` opens an LMDB environment directory and creates the directory when absent. LMDB has no `:memory:` environment equivalent.
- `dblm.close(db)` releases one FlatL handle.
- `dblm.get(db, key)` returns a binary-safe STRING or `null` when the key is absent.
- `dblm.set(db, key, value)` inserts or replaces a binary-safe STRING/BYTES value.
- `dblm.del(db, key)` returns whether a record was deleted.
- `dblm.has(db, key)` checks key existence.
- `dblm.count(db)` counts all records in the default database.
- `dblm.sync(db)` requests a synchronous environment flush.

Convenience operations use one LMDB transaction per call. Reads copy the value into FlatL-owned string-pool memory before aborting the read transaction; no mapped LMDB pointer escapes its transaction. The default database handle is obtained with `mdb_dbi_open(txn, NULL, 0, &dbi)` and retained per environment; it must not be assumed to be a usable DBI before opening it.

## Environment ownership

LMDB does not permit the same environment path to be opened multiple times in one process. A process-wide registry therefore canonicalizes paths and shares one `MDB_env`/default `MDB_dbi` across per-VM handles. Registry references are protected by a C11 atomic spin lock and the environment closes only when the final FlatL handle is released. Each VM keeps its own monotonically assigned public handle IDs.

`dblm` is marked `THREAD_SAFE` for the worker policy: LMDB environments support concurrent transactions, each native operation owns its transaction for the duration of the call, and the process-wide registry serializes only environment open/close/reference transitions. Explicit transaction and cursor handles are not yet exposed; their task/thread ownership rules remain the next design/implementation stage.

## Build integration

- Native: `dblm=1` (default) compiles `mdb.c`, `midl.c`, the DBLM runtime and native adapter from `external/lmdb/liblmdb/`.
- WASM: `Makefile.wasm` includes the same sources under `dblm=1`.
- `dblm=0` omits the module and LMDB sources.
- `dbsl` build options and SQLite implementation remain independent.
- LMDB probe scripts now default to `external/lmdb/liblmdb`, matching the vendored directory layout.

No `MDB_WRITEMAP` or `MDB_NOSYNC` flags are enabled. FLEditor IndexedDB persistence/export for LMDB environment directories is not part of this stage.

## Tests and documentation

Added seven passing cases under `test/cases/dblm/`: environment lifecycle, CRUD/update/count, reopen persistence, same-VM shared handles, binary/NUL and large values, invalid handles, and overlong keys. A cross-VM worker-sharing test was attempted but exposed a runtime scheduling failure and is deliberately excluded from this snapshot; task/worker sharing remains unvalidated.

Added `doc_src/natives/dblm.md`, the native module index entry, and `examples/dblm/01_kv_basics.fl`. Updated the Native module and thread-capability references.

## Validation

- `bin/run_tests 'dblm[1-5,7-8]' -v -e`: PASS (7/7).
- Focused existing DBSL regressions `dbsl[1,2,6,8,18,20]`: PASS (6/6).
- `make docs jwt=0 tls=0`: PASS (89 sections).
- `sh test/lmdb/run_all_probes.sh native`: PASS (Stages 870–874, mmap and locking).
- Native `flvm`/`flc` build with `dblm=1 jwt=0 tls=0`: PASS.
- `dblm=0` native build: PASS; module omitted from `flvm --mods`.
- Emscripten module build not run in this environment because `emcc` is unavailable. The user's earlier real Emscripten/Node Stage 870–874 probe results remain the filesystem feasibility evidence, not a validation of this new FlatL adapter.
- Full FlatL suite was not run.

## Remaining work

1. Validate process-wide environment sharing across worker VMs with a runtime test.
2. Explicit transaction handles: begin/commit/abort, cleanup on panic/task termination/runtime shutdown, and task/thread ownership checks.
3. Cursor APIs and exact/prefix/range/wildcard selector grammar, with key-order optimizations.
4. `dblm.find(db, keysSelector, query, limit, offset)` and `dblm.count(db, keysSelector, query)` using the existing JSON_QUERY parser/evaluator, including early-stop pagination and full-match count semantics.
5. Native/WASM parity tests for the complete API.
6. FLEditor browser persistence/export and project-asset handling for LMDB directories, separate from SQLite assets.
