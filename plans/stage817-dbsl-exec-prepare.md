# Stage 817 — SQLite SQL execution and statement preparation

## Scope

- Add `dbsl.exec(db, sql)` for executing SQL batches that do not return rows.
- Add `dbsl.prepare(db, sql)` for compiling exactly one SQL statement and returning a per-VM numeric statement handle.
- Track prepared statements in the owning `FlatDbslRuntime` and finalize all remaining statements before closing connections during VM teardown.
- Preserve the existing `dbsl.open` / `dbsl.close` behavior and native-only build integration.
- Add targeted pipeline tests and a runnable native example; update `doc_src/natives/dbsl.md`.

## Semantics

- `exec` uses `sqlite3_exec`; success returns `true`, failure raises a native panic with SQLite's error message.
- `prepare` uses `sqlite3_prepare_v2`; empty SQL, invalid SQL, invalid connection handles, and multiple statements are rejected.
- Statement handles are numeric and scoped to the VM. Bind/step/column/finalize APIs are intentionally deferred.
- A connection with an outstanding prepared statement remains busy for explicit `dbsl.close`; VM teardown finalizes statements before closing connections.

## Verification

Pending targeted `dbsl[1-3]` pipeline tests and native build checks.
