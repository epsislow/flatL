# Stage 1065 — DBMAR MariaDB/MySQL wire-compatible SQL client (Native)

## Status

**Implemented (v1 core).** Optional native module **`dbmar`** — 15-function API, Makefile `dbmar=0` default, vendored Connector/C 3.4.3 under `external/mariadb-connector-c/` (CMake `build-flatl/`). Integration tests need Docker + `FLAT_DBMAR_DSN`; **`make test-dbmar-mariadb`** / **`test-dbmar-mysql`**; audit **`08_EXTERNAL_DEPENDENCY_AUDIT.md` §10 DBMAR**; FLEditor **`docs/fleditor_site/examples/dbmar/`**.

**Prerequisite on `dbsl`:** [Stage 1064](stage1064-dbsl-result-row-metadata-api.md) and [Stage 1066](stage1066-dbsl-affected-rows-last-insert-id.md) are **implemented** in the tree. DBMAR must ship **full parity** with the current `dbsl` SQL client surface (15 functions below), not only the original eight core APIs.

## Goals

- Connect FlatL programs to **MariaDB** and **MySQL** servers over TCP using **MariaDB Connector/C**.
- Mirror **`dbsl`**’s explicit connection + prepared-statement model so SQL examples port with minimal renames (`dbsl.*` → `dbmar.*`, `open(path)` → `open(dsn)`).
- Include every **Stage 1064** helper already on `dbsl`: `columnCount`, `columnName`, `columnNames`, `row`, `rowObj` (same semantics: `null` at EOF, synthetic `$i` keys in `rowObj` only, **last-wins** on duplicate result column names).
- Include every **Stage 1066** helper already on `dbsl`: `affectedRows(db)`, `lastInsertId(db)` on the connection handle (including use inside SQL transactions).
- Ship as an **optional Native module**; **`dbmar=0` by default** on `make rebuild` / `make flvm` (same spirit as optional modules that are off until explicitly enabled).

## Non-goals (v1)

- **No WASM / FLEditor** integration (no browser MariaDB client, no IndexedDB project SQL files).
- No connection pooling, no ORM, no query builder.
- No second module for PostgreSQL or Redis (reserved names **`dbpg`**, **`dbreds`** — separate future stages).
- No guaranteed multi-statement `exec` batching until validated against Connector/C behavior (default: **one SQL statement per `exec`** in v1 unless tests prove otherwise).
- `ping` and other extras — defer past first DBMAR release.

## Full API parity with `dbsl` (reference: Stages 1064 + 1066)

DBMAR v1 exposes the **same 15 functions** as the current `dbsl` module (see [doc_src/natives/dbsl.md](../doc_src/natives/dbsl.md)). Only `open` differs (DSN string instead of filesystem path).

| # | `dbsl` (shipped) | `dbmar` (to implement) | Notes |
|---|---|---|---|
| 1 | `open` | `open` | `dbmar.open(dsn)` |
| 2 | `close` | `close` | |
| 3 | `exec` | `exec` | |
| 4 | `prepare` | `prepare` | |
| 5 | `bind` | `bind` | 1-based `?` |
| 6 | `step` | `step` | |
| 7 | `column` | `column` | 0-based |
| 8 | `finalize` | `finalize` | |
| 9 | `columnCount` | `columnCount` | Stage 1064 |
| 10 | `columnName` | `columnName` | Stage 1064 |
| 11 | `columnNames` | `columnNames` | Stage 1064 |
| 12 | `row` | `row` | Stage 1064 — internal step, LIST or `null` |
| 13 | `rowObj` | `rowObj` | Stage 1064 — internal step, OBJECT or `null` |
| 14 | `affectedRows` | `affectedRows` | Stage 1066 — connection scope |
| 15 | `lastInsertId` | `lastInsertId` | Stage 1066 — connection scope |

Behavioral details (metadata before/after `step`, `column` after `row` on the same row, transaction semantics for counters) must match the **implemented** `dbsl` docs and tests (`test/cases/dbsl/027`–`034`, `028` for counters).

## Module identity

| Item | Value |
|---|---|
| FlatL module name | `dbmar` |
| `use` line | `use native dbmar` |
| Make flag | `dbmar=1` / `dbmar=0` |
| C define | `FLAT_WITH_DBMAR=1` |
| Implementation files | `src/lib/mod_dbmar.c`, `src/lib/flat_dbmar_runtime.c` |
| External error provider | Fixed STRING **`mariadb`** in `panicExtErrSource()` (see **Error provider string** below). |

## Target servers

- **MariaDB** 10.6+ (primary test target).
- **MySQL** 8.0+ (wire-compatible smoke tests).
- Authentication methods supported in v1 must be **listed explicitly** after spike (e.g. `caching_sha2_password`, `mysql_native_password`, TLS-required auth).

## Connection API (v1 core)

Same eight functions as `dbsl`, with **DSN instead of filesystem path**:

| Function | Signature | Returns | Purpose |
|---|---|---|---|
| `dbmar.open` | `dbmar.open(dsn)` | NUMBER | Open a server connection. |
| `dbmar.close` | `dbmar.close(db)` | BOOL | Close **this** connection (`mysql_close` equivalent); finalize statements first. **Never** calls `mysql_library_end()` (see process lifecycle below). |
| `dbmar.exec` | `dbmar.exec(db, sql)` | BOOL | Non-row SQL and explicit transactions. |
| `dbmar.prepare` | `dbmar.prepare(db, sql)` | NUMBER | Single parameterized statement (`?` placeholders). |
| `dbmar.bind` | `dbmar.bind(stmt, index, value)` | BOOL | **One-based** parameter index. |
| `dbmar.step` | `dbmar.step(stmt)` | BOOL | `true` = row, `false` = done. |
| `dbmar.column` | `dbmar.column(stmt, index)` | FlatL value | **Zero-based** column index. |
| `dbmar.finalize` | `dbmar.finalize(stmt)` | BOOL | Release statement. |

### DSN (connection URI)

- `dbmar.open(dsn)` accepts one STRING **DSN/URI** parsed by MariaDB Connector/C.
- Relative paths, `:memory:`, and FLEditor project paths are **rejected** (`dbmar.open.dsn` / similar).
- TLS and charset options are passed through the query string; document minimal secure examples separately.

**URI schemes (document in `dbmar.md`):**

| Server | Recommended scheme | Example (local Docker fixtures below) |
|--------|-------------------|----------------------------------------|
| **MariaDB** | `mariadb://` | `mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4` |
| **MySQL 8** | `mysql://` (also test `mariadb://` against MySQL if Connector/C accepts it) | `mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4` |

Use **`charset=utf8mb4`** in documentation and fixtures. User, password, host, port, and database name are whatever the server was configured with; the examples above match `test/dbmar/README.md`.

**FlatL (tests — env var, arrow binding):**

```flatl
use native env
use native dbmar

env.get('FLAT_DBMAR_DSN') -> dsn
dbmar.open(dsn) -> db
```

**FlatL (teaching examples — literal DSN in source, no `env`):**

```flatl
use native dbmar

db = dbmar.open('mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4')
```

Handles are numeric, VM-local, same lifetime rules as `dbsl`.

## Result metadata and row helpers (parity with Stage 1064)

| Function | Notes |
|---|---|
| `dbmar.columnCount(stmt)` | Result metadata after `prepare`. |
| `dbmar.columnName(stmt, index)` | Invalid index → `dbmar.column.name.index`. |
| `dbmar.columnNames(stmt)` | LIST of STRING, length = `columnCount`. |
| `dbmar.row(stmt)` | Internal step; LIST or `null`. |
| `dbmar.rowObj(stmt)` | Internal step; OBJECT or `null`; duplicate display names → **last-wins** (same as Stage 1064). |

Cell type mapping: mirror `dbsl.column` where wire types align; **MySQL/MariaDB-specific** types use the v1 table below (document in `dbmar.md` next to `dbsl`’s SQLite table).

| Server / wire type (typical) | FlatL value | Notes |
|------------------------------|-------------|--------|
| `NULL` | `null` | |
| Integer types (`TINYINT` … `BIGINT`, `BIT` as integer) | NUMBER | Values outside exact IEEE integer range may lose precision; document limits. |
| `FLOAT` / `DOUBLE` | NUMBER | |
| `DECIMAL` / `NUMERIC` | STRING | Avoid silent precision loss; use server string form (same digits as returned by Connector/C). |
| `DATE` / `TIME` / `DATETIME` / `TIMESTAMP` | STRING | ISO-like or server default textual form from the client library (document one canonical example per type in docs). |
| `CHAR` / `VARCHAR` / `TEXT` / enum labels | STRING | `utf8mb4` end-to-end in fixtures. |
| `BINARY` / `BLOB` | STRING | Binary-safe STRING (same spirit as SQLite BLOB → STRING in `dbsl`). |
| `JSON` (MySQL/MariaDB JSON column) | STRING | JSON text as returned by the server/client, not a FlatL OBJECT. |
| `YEAR`, spatial, other exotic | STRING | v1 default unless a test proves a safe NUMBER mapping. |

## Write counters (parity with Stage 1066)

| Function | Notes |
|---|---|
| `dbmar.affectedRows(db)` | Rows changed by the last mutating statement on this connection (Connector/C equivalent of Stage 1066). |
| `dbmar.lastInsertId(db)` | Auto-increment / insert id after last `INSERT` on this connection; document `BIGINT` / NUMBER precision limits. |

## Error handling

- FlatL validation errors → `dbmar.*` panic reasons; never mislabeled as server errors.
- Server/protocol errors → panic + generic external error with Connector/C message and error codes (document mapping to `panicExtErrCode()` / `panicExtErrCode2()`).
- `~` and `panicExt*` same lifecycle as `dbsl` ([External errors — `panicExt*`](../doc_src/PANIC_EXTERNAL_ERRORS.md)).

### Error provider string (`panicExtErrSource`)

FlatL’s **external error API is provider-neutral** (`panicExtError`, `panicExtErrCode`, `panicExtErrCode2`, `panicExtErrSource`). Each native module picks one **short, stable** source id when the **server/library** fails—not when FlatL rejects a bad handle or index.

| Module | Typical source string | Meaning |
|--------|----------------------|---------|
| `dbsl` | `sqlite3` | SQLite C API error |
| `http` | `libcurl` | Transport library |
| `dblm` | `lmdb` | LMDB return code |
| **`dbmar`** | **`mariadb`** | MariaDB Connector/C (`mysql_*` / `mariadb_*`) diagnostics |

We use **`mariadb`** (not `mysql`) because the linked client is **MariaDB Connector/C**, and the name matches the module branding (`dbmar`). The string is for logging and `~` handlers (“who produced this error?”), not the SQL dialect. Programs that branch on `panicExtErrSource() == 'mariadb'` stay valid whether the DSN points at a MariaDB or MySQL 8 server.

Primary / extended codes map from Connector/C (`mysql_errno`, `mariadb_errno` / sqlstate) into `panicExtErrCode()` / `panicExtErrCode2()` as far as the C API exposes distinct integers; document the exact mapping in `dbmar.md`.

## Build and dependency

Mirror **`dbsl`** / **`dbsl_compile`**:

| Flag | Meaning |
|---|---|
| `dbmar=0` (**default**) | Module omitted from `flvm` / `flatl`; `run_tests` cases with `mods = "dbmar"` **skip** (missing mod). |
| `dbmar=1` | Enable the native module in `flvm` / `flatl`. |
| `dbmar_compile=1` (**default when `dbmar=1`**, same as `dbsl_compile ?= 1`) | Compile the **stripped vendored** Connector/C tree under `external/`. |
| `dbmar_compile=0` | Do not compile vendored sources; link the **system** library via `pkg-config` (`libmariadb` / `mariadb`). Build fails with a clear error if dev packages are missing (same spirit as `dbsl_compile=0`). |

**Default rebuild policy (agreed):** Makefile defaults **`dbmar ?= 0`**. Ordinary `make rebuild` does **not** pull in Connector/C. When a developer sets **`dbmar=1`**, **`dbmar_compile` defaults to `1`** like `dbsl_compile` (bundled vendored tree unless overridden with `dbmar_compile=0`).

### Stripped bundled tree (preferred default)

Do **not** vendor the full upstream tarball (`unittest/`, `benchmark/`, `win/packaging/`, CMake installer assets, etc.). Check in only what FlatL needs to **build the client library** on all supported hosts:

- `include/` (public headers: `mysql.h`, `mariadb_*.h`, …)
- `libmariadb/` sources required for connect, query, prepared statements, result metadata, and errors
- Minimal `plugins/pvio` (sockets) and auth plugins needed for v1 (document after spike; avoid unused replication/RPL unless required)
- Embedded **`external/zlib`** only if the chosen source subset still requires it (many upstream trees bundle zlib; prefer the minimal zlib files actually compiled)
- A small `external/mariadb-connector-c/README.md` recording **upstream version**, **LGPL** obligation, and the **exact file list** copied from the official release (reproducible upgrades)

Target: git footprint **well below** full ~1.4 MB tarball expanded (~10–20 MB with tests); aim for a **low single-digit MB** vendored tree (order-of-magnitude smaller than `external/sqlite/sqlite3.c`’s ~10 MB amalgamation is not required, but avoid bloating `external/` like a full connector distribution).

**Makefile integration** should compile only the vendored file list (explicit `DBMAR_VENDOR_SRC` or a tiny `CMake`/script invoked once when refreshing the vendor drop), with **bounded parallelism / memory** on constrained hosts (same discipline as other large `external/` builds on Termux).

### Supported platforms (native `dbmar` only)

FlatL ships on **Linux**, **WSL**, **Termux (Android)**, and **Windows (MSYS2/MinGW)**. DBMAR v1 must be buildable on each when `dbmar=1`:

| Host | `dbmar_compile=1` (bundled) | `dbmar_compile=0` (system) |
|---|---|---|
| Linux / WSL | Stripped `external/` + generic Makefile sources; no glibc-only assumptions without guards. | `libmariadb-dev` (or distro equivalent) + `pkg-config`. |
| Termux | Same stripped tree; watch **RAM/CPU** during compile (fewer parallel jobs if needed). | `pkg install mariadb` / dev package providing `libmariadb` + `pkg-config` when available; document exact Termux package names after spike. |
| Windows MSYS2 | Bundled subset must compile with **MinGW** (no MSVC-only paths in vendored list); TLS may use OpenSSL linked like other native modules or vendored secure backend—decide in spike and document. | MSYS2 `mingw-w64-*-mariadb-connector-c` (or `mysql`) dev package + `pkg-config`. |

**Not in v1:** WASM, Visual Studio toolchain outside the existing MSYS2 path, or OS targets FlatL does not already build for.

### TLS and optional features (spike)

- Document which TLS backend the stripped build uses per OS (OpenSSL vs Schannel vs none for local dev only).
- Defer replication (`mariadb_rpl`), bulk helpers, and unused auth plugins unless a v1 test requires them.

### `mysql_library_init` / `mysql_library_end` (process lifecycle)

MariaDB Connector/C (like libcurl) expects **one-time process setup** before other client APIs are used from multiple places:

- **`mysql_library_init(argc, argv, groups)`** (or the newer `mariadb_library_init` alias depending on version): load client plugins, SSL backends, and other global state.
- **`mysql_library_end()`**: release that global state; must run only after **all** connections are closed and no thread still calls the library.

**Connection vs process (agreed):**

| Layer | FlatL / C API | Scope |
|-------|----------------|--------|
| Per connection | `dbmar.open` / `dbmar.close` | One `MYSQL *` per numeric `db` handle; `close` releases **only** that connection after finalizing its statements. Same idea as `dbsl.close` → `sqlite3_close`, not “shut down SQLite globally”. |
| Process | `mysql_library_init` / `mysql_library_end` | Global Connector/C state shared by **all** connections in the process. |

**`dbmar.close(db)` must not call `mysql_library_end()`.** Calling `library_end` from `close` would tear down the client library for the whole process while other `db` handles (or other threads) may still be connected—undefined behavior. Document this in `dbmar.md`.

**FlatL pattern (mirror `curl_global_init` / `flat_http_prepare()`):**

1. Expose something like **`flat_dbmar_prepare()`** (name TBD) called from the same host startup path that prepares HTTP/TLS when worker threads exist; it runs **`mysql_library_init`** behind a **process-wide once** gate (atomic or `pthread_once`). **Idempotent** if the first `dbmar.open` runs before the host calls prepare.
2. **`dbmar.open`** may rely on lazy init through that gate if prepare was not called yet (main-thread-only dev); worker hosts must call prepare before concurrent `dbmar.*`.
3. **v1 default on `flvm` exit:** do **not** call `mysql_library_end()` (same as no `curl_global_cleanup()` today)—avoids teardown races if connections, worker threads, or lazy opens remain. OS process exit reclaims memory.
4. **Graceful process shutdown (optional, post-v1 or embedder API):** after **every** `dbmar.close` (and VM teardown that auto-closes handles), when the connection count is **zero** and **no** thread will call `dbmar.*`, the host may invoke a single **`flat_dbmar_shutdown()`** (name TBD) that calls **`mysql_library_end()` once**. Not triggered from individual `close` calls; not required for ordinary CLI `flvm` runs in v1.
5. **Thread safety:** treat Connector/C as “initialize once before concurrent native `dbmar.*` from multiple VM contexts” until the concurrency audit certifies stricter guarantees; record status in the dependency audit.

### LGPL and audit note

MariaDB Connector/C is **LGPL**. The stripped `external/mariadb-connector-c/` tree must ship **`README.md`** with upstream version, license text pointer, and **exact vendored file list** (reproducible upgrades). The FlatL binary that **statically** links vendored objects must remain compliant (object files relinkable, license notice in distribution docs—follow the same discipline as other LGPL/native deps in the repo).

Update [08 — External Dependency Concurrency Audit](08_EXTERNAL_DEPENDENCY_AUDIT.md) with a **§ DBMAR / MariaDB Connector/C** subsection: bundled version, init/end policy above, per-connection `MYSQL *` ownership (one handle per FlatL db id, no cross-VM sharing), prepared-statement handle rules, and `PENDING_THREAD_SAFETY_VALIDATION` until worker + TSAN matrix exists.

### Audit and checklist

- Record license (**LGPL**), init/end lifecycle, and thread-safety notes in [08 — External Dependency Concurrency Audit](08_EXTERNAL_DEPENDENCY_AUDIT.md) (subsection above).
- Native module checklist: `flat_native.h`, `native_registry.c`, `native_dispatch.c`, `mod_dbmar.c`, `flat_dbmar_runtime.c`, `TOOLCHAIN.md` flags, docs, tests, `make flvm --mods`.

## Documentation and examples

- `doc_src/natives/dbmar.md` (new): full **15-function** API, DSN section (**`mariadb://`** vs **`mysql://`**, `charset=utf8mb4`, host/port/database), error/provider `mariadb`, Native-only / no WASM.
- Row in `doc_src/natives/README.md` WASM matrix: **Native ✅ · WASM ❌**.
- **`examples/native/dbmar/`** — runnable with `bin/flvm`; **literal DSN strings** in `.fl` (fixture credentials matching `test/dbmar/README.md`), for learning and copy-paste.
- **`docs/fleditor_site/examples/dbmar/`** — same teaching style (literal DSN); site text states **Native `flvm` only**, not FLEditor WASM in v1.

Tests do **not** use literal DSN in `program.fl`; they use **`FLAT_DBMAR_DSN`** (see below).

## Testing strategy

### Principles (agreed)

- **`mods = "dbmar"`** on every case; `run_tests` **skips** when `dbmar` is not in `bin/flvm --mods` (existing mechanism).
- **`categ = "default"`** (omit `categ` or set explicitly to `default`) — **no** separate `dbmar` category; dbmar cases participate in normal `make test` **only when** the module is built and a server + DSN are available.
- **Default `make rebuild` uses `dbmar=0`** → dbmar cases **skip** for most developers (no Connector/C, no server required for green `make test`).
- **Integration variable:** process env **`FLAT_DBMAR_DSN`** (name is **DSN**, not DNS). Test programs:

```flatl
use native env
use native dbmar

env.get('FLAT_DBMAR_DSN') -> dsn
dbmar.open(dsn) -> db
```

- **`FLAT_DBMAR_DSN` must be set** when running integration suites (shell export or `[env]` in `case.toml`). If the variable is **unset or empty**, cases **fail** (no skip)—agreed; developers enable `dbmar=1` and Docker only when exercising these folders.

### Docker fixtures (`test/dbmar/`)

| File | Service | Host port | Documented DSN |
|------|---------|-----------|----------------|
| `docker-compose-mariadb.yml` | MariaDB 10.x | **3307** | `mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4` |
| `docker-compose-mysql.yml` | MySQL 8.x | **3308** (distinct from MariaDB) | `mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4` |

- **`test/dbmar/README.md`**: how to `docker compose -f … up -d`, credentials, ports, both DSN strings, and the exact `export FLAT_DBMAR_DSN=…` before `bin/run_tests dbmar`.
- Init SQL: user `flatl`, password `flatl`, database `flatl_test` (local fixtures only).

### Running integration tests

1. `docker compose -f test/dbmar/docker-compose-mariadb.yml up -d` (or MySQL compose on 3308).
2. `export FLAT_DBMAR_DSN='…'` (copy from README).
3. `make flvm dbmar=1 dbmar_compile=0` (or `dbmar_compile=1` for bundled connector).
4. `bin/run_tests dbmar_mariadb` and/or `bin/run_tests dbmar_mysql` (optionally `-e`), with the matching `FLAT_DBMAR_DSN`.

Optional Makefile targets **`test-dbmar-mariadb`** / **`test-dbmar-mysql`**: compose up + export DSN + `run_tests` (document in `TOOLCHAIN.md`).

### Termux / Windows without Docker

- Start MariaDB/MySQL any way you prefer; set **`FLAT_DBMAR_DSN`** to match. Same FlatL tests.

### Case layout (two suites, agreed)

| Directory | Server under test | Run when |
|-----------|-------------------|----------|
| **`test/cases/dbmar_mariadb/`** | MariaDB (compose **3307**) | `export FLAT_DBMAR_DSN='mariadb://…3307/…'` then `bin/run_tests dbmar_mariadb` |
| **`test/cases/dbmar_mysql/`** | MySQL 8 (compose **3308**) | `export FLAT_DBMAR_DSN='mysql://…3308/…'` then `bin/run_tests dbmar_mysql` |

Same env var name, different URI per suite. Each case: **`mods = "dbmar"`**, **`categ = default`**. Programs still use `env.get('FLAT_DBMAR_DSN') -> dsn` (no literal DSN in `program.fl`).

- **No WASM** tests in v1.
- Unique table names or per-case cleanup on shared `flatl_test`.
- Coverage (both folders, parallel case ids where useful): connect, CRUD, prepare/`?`, transactions, all **15** APIs, UTF-8, `rowObj` last-wins, auth/connection failures, type round-trips per mapping table (`DECIMAL`/`DATETIME`/`JSON` as STRING).

**No CI / jobs in scope for this stage** — manual and local Docker only.

## Implementation phasing

1. **Spike**: Connector/C link, minimal `open` / `exec` / `close` in C test binary.
2. **Core eight APIs** wired like `mod_dbsl.c`.
3. **Stage 1064 parity**: `columnCount`, `columnName`, `columnNames`, `row`, `rowObj` (port or share small internal row/materializer helpers with `dbsl` where practical).
4. **Stage 1066 parity**: `affectedRows`, `lastInsertId` on the connection handle.
5. Docs (`dbmar.md` mirrors `dbsl.md` sections for all 15 functions), examples, `run_tests`, dependency audit note.

## Naming context (future stores)

| Future module | Reserved role |
|---|---|
| `dbpg` | PostgreSQL client (not this stage). |
| `dbreds` | Redis (not this stage; not wire SQL). |
| `dbsl` / `dblm` | Embedded SQLite / LMDB (unchanged). |

## Verification

- `make rebuild dbmar=1` with bundled or system connector.
- Default tree: `make rebuild` with `dbmar=0` → dbmar cases skip; with `dbmar=1`, Docker + `FLAT_DBMAR_DSN`, `bin/run_tests dbmar_mariadb` and `dbmar_mysql` pass when each compose stack is up.
- `make docs`.

## Relationship to Stages 1064 and 1066 on `dbsl`

Treat the **shipped `dbsl` module** as the contract reference for all **15** functions: naming, indexing (bind 1-based, column 0-based), EOF `null`, `rowObj` last-wins, synthetic `$i` keys, and connection-scoped `affectedRows` / `lastInsertId` (last mutating statement, valid inside transactions). DBMAR copies behavior; only the wire driver, error provider (`mariadb`), and `open(dsn)` differ from `dbsl`.