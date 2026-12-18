# Stage 1066 — DBSL `affectedRows` and `lastInsertId`

## Status

**Implemented** in the tree (tests `dbsl/028`, docs). **Immediately follows** [Stage 1064 — DBSL result metadata and row fetch helpers](stage1064-dbsl-result-row-metadata-api.md). Do not start 1066 until 1064 is merged and tested.

## Goals

- Add **`dbsl.affectedRows(db)`** and **`dbsl.lastInsertId(db)`** on the **connection** handle, mirroring familiar SQL client semantics.
- Use SQLite’s connection-scoped counters (`sqlite3_changes`, `sqlite3_last_insert_rowid`).
- Ship on **Native and WASM** wherever `dbsl` is enabled.
- Document when to call relative to `exec`, `step`, and `row` / `rowObj`.

## Non-goals

- No change to FlatL **LIST/OBJECT VM caps** (`FLAT_LIST_MAX_ELEMS`, `FLAT_OBJ_MAX_KEYS`, etc.); Stage 1064 already documents inherited limits.
- No `affectedRows` / `lastInsertId` on the **statement** handle in this stage (connection only).
- No bigint/wider-than-NUMBER insert-id API; document NUMBER precision limits for very large rowids if needed.

## API

| Function | Signature | Returns | Purpose |
|---|---|---|---|
| `dbsl.affectedRows` | `dbsl.affectedRows(db)` | NUMBER | Rows changed by the **most recent** `INSERT` / `UPDATE` / `DELETE` on this connection. |
| `dbsl.lastInsertId` | `dbsl.lastInsertId(db)` | NUMBER | Rowid from the **most recent** successful `INSERT` on this connection. |

Invalid or closed `db` → existing-style `dbsl.*` handle panic reasons (not SQLite errors).

## Semantics (SQLite)

- **`affectedRows`**: maps to `sqlite3_changes(db)` after the caller’s last mutating operation completed successfully on that connection (`dbsl.exec`, or `dbsl.step` / `dbsl.row` / `dbsl.rowObj` that finished an `INSERT`/`UPDATE`/`DELETE` without SQLite error).
- **`lastInsertId`**: maps to `sqlite3_last_insert_rowid(db)`; meaningful after `INSERT`; typically `0` when no insert has run on the connection (document exact SQLite behavior in `dbsl.md`).
- **`SELECT`** and other non-mutating statements do not reset `lastInsertId` in SQLite, but may leave **`affectedRows`** at `0` or unchanged per SQLite rules — document clearly.
- Values are read **at call time**; another statement on the same connection overwrites what the next read returns.
- **`~`**: these are pure reads of SQLite state; they should not populate external SQLite errors unless the implementation explicitly opens a diagnostic path (default: no external error on success).

## Usage sketch (FlatL)

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.exec(db, 'CREATE TABLE t (id INTEGER PRIMARY KEY AUTOINCREMENT, n TEXT)')
  dbsl.exec(db, "INSERT INTO t (n) VALUES ('a')")
  dbsl.affectedRows(db) -> n
  dbsl.lastInsertId(db) -> id
  dbsl.close(db)
  OK
```

After prepared `INSERT`:

```flatl
  ins = dbsl.prepare(db, 'INSERT INTO t (n) VALUES (?)')
  dbsl.bind(ins, 1, 'b')
  dbsl.step(ins)
  dbsl.affectedRows(db) -> n
  dbsl.lastInsertId(db) -> id
  dbsl.finalize(ins)
```

## Implementation outline

1. **`flat_dbsl_runtime.c`**: thin wrappers around `sqlite3_changes` / `sqlite3_last_insert_rowid` for a validated connection entry.
2. **`mod_dbsl.c`**, **`flat_native.h`**, registry, dispatch.
3. **Docs** + **examples** + **`test/cases/dbsl/`**:
   - `exec` insert → `affectedRows == 1`, `lastInsertId` increments.
   - prepared insert → same.
   - update/delete → `affectedRows` matches count; `lastInsertId` unchanged from prior insert unless another insert ran.
   - invalid `db` handle → panic.

## Verification

- Same as Stage 1064: `make rebuild dbsl=1`, WASM when applicable, `bin/run_tests`, `make docs`.

## Follow-on

- **[Stage 1065 — DBMAR](stage1065-dbmar-mariadb-mysql-client-module.md)** should add **`dbmar.affectedRows(db)`** and **`dbmar.lastInsertId(db)`** with Connector/C equivalents (`mysql_affected_rows`, `mysql_insert_id` or documented API) **in the same release wave as DBMAR core**, copying this stage’s connection-handle shape and docs structure after Stage 1064 row/metadata parity lands.