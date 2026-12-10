# Stage 816 — SQLite connection lifecycle (`dbsl.open` / `dbsl.close`)

## Scope delivered

- Add the native FlatL API `dbsl.open(path)` and `dbsl.close(db)`.
- `open` passes the path directly to SQLite, opens read/write, and creates a missing database file. `:memory:` is supported.
- Return a numeric connection handle, scoped to the VM that created it.
- Reject invalid and already-closed handles.
- Close every still-open connection during VM teardown, including abnormal VM termination paths that run normal resource teardown.
- Keep the implementation native-only and compile it only when `dbsl=1`.
- Add native module documentation and a runnable FlatL example/test case.

## Runtime design

`FlatDbslRuntime` is embedded in each VM state and owns a bounded registry of up to 64 open SQLite connections. The runtime generates per-VM numeric IDs and resolves handles only against that registry. No process-global connection registry is used. `sqlite3_open_v2` uses `SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX`; `sqlite3_close` is used for explicit close so SQLite reports `SQLITE_BUSY` rather than silently finalizing active statements.

## Verification

- C syntax checks passed for the changed VM, native dispatch/registry, and dbsl implementation translation units.
- Standalone runtime smoke test passed: in-memory open, explicit close, rejection of a repeated close, second open, and automatic runtime destruction (`dbsl-runtime-smoke-ok`).
- A full `make flvm jwt=0 -j4 V=1` build was attempted but exceeded the available execution window; no complete toolchain build or FlatL test-suite pass is claimed.
- The FlatL pipeline test and example are added but could not be run because the full `flvm` build did not finish.

## Not included

Prepared statements, bind/step/column/finalize, SQL execution helpers, transactions, changes/last-insert ID, BLOB mapping, and WASM persistence are subsequent stages.
