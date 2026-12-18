# Stage 1065 — DBMAR MariaDB/MySQL wire-compatible SQL client (Native)

## Status

**Not implemented.** Planning only. New optional native module **`dbmar`** (5 letters, `db` prefix). Depends on [Stage 1064](stage1064-dbsl-result-row-metadata-api.md) (row/metadata) and [Stage 1066](stage1066-dbsl-affected-rows-last-insert-id.md) (`affectedRows` / `lastInsertId` shape); implement **1064 → 1066** on `dbsl` before DBMAR so both drivers stay aligned.

## Goals

- Connect FlatL programs to **MariaDB** and **MySQL** servers over TCP using **MariaDB Connector/C**.
- Mirror **`dbsl`**’s explicit connection + prepared-statement model so SQL examples port with minimal renames.
- Include the **Stage 1064** helpers: `columnCount`, `columnName`, `columnNames`, `row`, `rowObj` with the same semantics (including `null` at EOF, synthetic `$i` keys, `rowObj` **last-wins** on duplicate display names).
- Ship as an **optional Native module** (`make dbmar=1`), disabled by default until integration is complete.

## Non-goals (v1)

- **No WASM / FLEditor** integration (no browser MariaDB client, no IndexedDB project SQL files).
- No connection pooling, no ORM, no query builder.
- No second module for PostgreSQL or Redis (reserved names **`dbpg`**, **`dbreds`** — separate future stages).
- No guaranteed multi-statement `exec` batching until validated against Connector/C behavior (default: **one SQL statement per `exec`** in v1 unless tests prove otherwise).
- `ping` and other extras — defer past first DBMAR release.
- **`dbmar.affectedRows(db)`** and **`dbmar.lastInsertId(db)`** — required in the **first DBMAR release**, same connection-handle API as [Stage 1066](stage1066-dbsl-affected-rows-last-insert-id.md) (implement alongside core eight + Stage 1064 helpers, not left for a later DBMAR version).

## Module identity

| Item | Value |
|---|---|
| FlatL module name | `dbmar` |
| `use` line | `use native dbmar` |
| Make flag | `dbmar=1` / `dbmar=0` |
| C define | `FLAT_WITH_DBMAR=1` |
| Implementation files | `src/lib/mod_dbmar.c`, `src/lib/flat_dbmar_runtime.c` (name TBD) |
| External error provider | Document as **`mariadb`** (or single fixed string aligned with Connector/C diagnostics) |

## Target servers

- **MariaDB** 10.6+ (primary test target).
- **MySQL** 8.0+ (wire-compatible smoke tests).
- Authentication methods supported in v1 must be **listed explicitly** after spike (e.g. `caching_sha2_password`, `mysql_native_password`, TLS-required auth).

## Connection API (v1 core)

Same eight functions as `dbsl`, with **DSN instead of filesystem path**:

| Function | Signature | Returns | Purpose |
|---|---|---|---|
| `dbmar.open` | `dbmar.open(dsn)` | NUMBER | Open a server connection. |
| `dbmar.close` | `dbmar.close(db)` | BOOL | Close connection; finalize statements first. |
| `dbmar.exec` | `dbmar.exec(db, sql)` | BOOL | Non-row SQL and explicit transactions. |
| `dbmar.prepare` | `dbmar.prepare(db, sql)` | NUMBER | Single parameterized statement (`?` placeholders). |
| `dbmar.bind` | `dbmar.bind(stmt, index, value)` | BOOL | **One-based** parameter index. |
| `dbmar.step` | `dbmar.step(stmt)` | BOOL | `true` = row, `false` = done. |
| `dbmar.column` | `dbmar.column(stmt, index)` | FlatL value | **Zero-based** column index. |
| `dbmar.finalize` | `dbmar.finalize(stmt)` | BOOL | Release statement. |

### DSN

- Accept a single STRING **DSN/URI** understood by MariaDB Connector/C (document canonical examples):

  `mariadb://user:password@host:3306/database?charset=utf8mb4`

- Relative paths, `:memory:`, and FLEditor project paths are **rejected** (`dbmar.open.dsn` / similar).
- TLS and charset options are passed through the DSN; document minimal secure example (TLS on, no secrets in repo tests).

Handles are numeric, VM-local, same lifetime rules as `dbsl`.

## Result metadata and row helpers (parity with Stage 1064)

| Function | Notes |
|---|---|
| `dbmar.columnCount(stmt)` | Result metadata after `prepare`. |
| `dbmar.columnName(stmt, index)` | Invalid index → `dbmar.column.name.index`. |
| `dbmar.columnNames(stmt)` | LIST of STRING, length = `columnCount`. |
| `dbmar.row(stmt)` | Internal step; LIST or `null`. |
| `dbmar.rowObj(stmt)` | Internal step; OBJECT or `null`; duplicate display names → **last-wins** (same as Stage 1064). |

Cell type mapping matches `dbsl.column` where possible; document server-specific types (e.g. `DECIMAL`, `DATETIME`, `JSON` column types) as STRING or NUMBER per spike table.

## Write counters (parity with Stage 1066)

| Function | Notes |
|---|---|
| `dbmar.affectedRows(db)` | Rows changed by the last mutating statement on this connection (Connector/C equivalent of Stage 1066). |
| `dbmar.lastInsertId(db)` | Auto-increment / insert id after last `INSERT` on this connection; document `BIGINT` / NUMBER precision limits. |

## Error handling

- FlatL validation errors → `dbmar.*` panic reasons; never mislabeled as server errors.
- Server/protocol errors → panic + generic external error with Connector/C message and error codes (document mapping to `panicExtErrCode()` / `panicExtErrCode2()`).
- `~` and `panicExt*` same lifecycle as `dbsl` ([External errors — `panicExt*`](../doc_src/PANIC_EXTERNAL_ERRORS.md)).

## Build and dependency

- **Bundled** Connector/C under `external/` **or** `dbmar_compile=0` linking system library (mirror `dbsl` / `dbsl_compile` pattern).
- Record license, thread-safety, and `mysql_library_init` / shutdown policy in an update to [08 — External Dependency Concurrency Audit](08_EXTERNAL_DEPENDENCY_AUDIT.md) when implementation starts.
- Native module checklist: `flat_native.h`, `native_registry.c`, `native_dispatch.c`, `mod_dbmar.c`, docs, tests, `make flvm --mods`.

## Documentation and examples

- `doc_src/natives/dbmar.md` (new).
- Row in `doc_src/natives/README.md` WASM matrix: **Native ✅ · WASM ❌**.
- Examples under `examples/native/dbmar/` (DSN from env var in README; tests use local socket/TCP fixture).

## Testing strategy

- `test/cases/dbmar/` with `mods = "dbmar"`.
- Harness skips when module not built.
- CI/dev: optional Docker MariaDB + MySQL services; tests use dedicated database/user, no shared production DSN.
- Coverage: connect, CRUD, prepared `?`, transactions via `exec`, metadata helpers, `row`/`rowObj`, connection failure, auth failure, `rowObj` last-wins with repeated column names, charset UTF-8 string round-trip.

## Implementation phasing

1. **Spike**: Connector/C link, minimal `open` / `exec` / `close` in C test binary.
2. **Core eight APIs** wired like `mod_dbsl.c`.
3. **Stage 1064 parity**: metadata + `row` / `rowObj` (port or share small internal “SQL row materializer” helpers if practical).
4. Docs, examples, `run_tests`, dependency audit note.

## Naming context (future stores)

| Future module | Reserved role |
|---|---|
| `dbpg` | PostgreSQL client (not this stage). |
| `dbreds` | Redis (not this stage; not wire SQL). |
| `dbsl` / `dblm` | Embedded SQLite / LMDB (unchanged). |

## Verification

- `make rebuild dbmar=1` with bundled or system connector.
- `bin/run_tests` dbmar cases when server fixture available; document skip policy when no server.
- `make docs`.

## Relationship to Stage 1064

Implement and stabilize **DBSL** metadata/row APIs in Stage 1064 first; treat that stage as the **contract reference** for naming, indexing (bind 1-based, column 0-based), EOF `null`, and `rowObj` rules. DBMAR copies behavior; only the wire driver and DSN open path differ.