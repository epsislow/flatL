# Native dbsl — SQLite

`dbsl` is FlatL's SQLite database driver. It exposes a small, explicit API over SQLite: open a connection, execute SQL, prepare parameterized statements, bind values, step through result rows, read columns, and finalize statements.

The module is optional. Declare it in every `.fl` source file that uses it:

```flatl
use native dbsl
```

## API summary

| Function | Signature | Returns | Purpose |
|---|---|---|---|
| `dbsl.open` | `dbsl.open(path)` | NUMBER (connection handle) | Open or create a SQLite database. Use `:memory:` for an in-memory database. |
| `dbsl.close` | `dbsl.close(db)` | BOOL | Close a connection. All prepared statements must first be finalized. |
| `dbsl.exec` | `dbsl.exec(db, sql)` | BOOL | Execute SQL without returning rows; accepts multiple statements. |
| `dbsl.prepare` | `dbsl.prepare(db, sql)` | NUMBER (statement handle) | Compile one SQL statement for binding and/or row iteration. |
| `dbsl.bind` | `dbsl.bind(stmt, index, value)` | BOOL | Bind a FlatL value to a one-based SQL parameter index. |
| `dbsl.binds` | `dbsl.binds(stmt, values)` | BOOL | Bind each LIST element to parameters `1..n` (same rules as repeated `bind`). |
| `dbsl.step` | `dbsl.step(stmt)` | BOOL | Advance a statement; `true` means a row is available, `false` means completion. |
| `dbsl.column` | `dbsl.column(stmt, index)` | FlatL value | Read a column from the current row using a zero-based index. |
| `dbsl.finalize` | `dbsl.finalize(stmt)` | BOOL | Release a prepared statement. |
| `dbsl.columnCount` | `dbsl.columnCount(stmt)` | NUMBER | Result column count for a prepared statement. |
| `dbsl.columnName` | `dbsl.columnName(stmt, index)` | STRING | One result column name; zero-based `index`. |
| `dbsl.columnNames` | `dbsl.columnNames(stmt)` | LIST of STRING | All result column names in order. |
| `dbsl.row` | `dbsl.row(stmt)` | LIST or `null` | Step once; return a positional row LIST, or `null` at end. |
| `dbsl.rowObj` | `dbsl.rowObj(stmt)` | OBJECT or `null` | Step once; return an OBJECT keyed by column names, or `null` at end. |
| `dbsl.affectedRows` | `dbsl.affectedRows(db)` | NUMBER | Rows changed by the last mutating statement on this connection. |
| `dbsl.lastInsertId` | `dbsl.lastInsertId(db)` | NUMBER | Rowid from the last successful `INSERT` on this connection. |

Connection and statement handles are numeric runtime handles, not SQLite pointers. They belong to the VM that created them and must not be passed to another VM.

## Functions

### `dbsl.open(path)`

Opens a database and returns its connection handle.

- `path` is a STRING filesystem path or SQLite's special `:memory:` name.
- A filesystem path is opened read/write and created when it does not exist.
- Native builds pass the path directly to SQLite. File extensions are unrestricted; the extension does not determine database behavior.
- In FLEditor WASM, relative paths are resolved inside the private project SQLite workspace. Project database bytes are loaded from and saved to IndexedDB around a Run.
- In FLEditor, `:memory:` is transient and is not persisted between Runs.
- Opening a registered project SQLite path while a `file.*` handle owns that path fails with `dbsl.path.busy`.
- If SQLite itself cannot open the path, the generic external error state records its diagnostic and primary/extended result codes. Path validation and project-workspace errors remain ordinary DBSl failures.

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.close(db)
  OK
```

For a file-backed database:

```flatl
db = dbsl.open('inventory.sqlite')
```

### `dbsl.close(db)`

Closes the connection identified by `db` and returns `true` on success.

- Finalize every prepared statement belonging to the connection before closing it.
- SQLite can reject a close while statements remain active; this SQLite `BUSY` failure populates the generic external error state with its diagnostic and result codes.
- Closing an invalid or already-closed handle causes a native panic without being mislabeled as a SQLite error.
- Any connection still open when its VM terminates is closed automatically; explicit close is still recommended for predictable resource lifetime.

```flatl
db = dbsl.open(':memory:')
dbsl.close(db)
```

### `dbsl.exec(db, sql)`

Executes SQL that does not need row-by-row results and returns `true` on success.

Use it for schema statements and commands such as `CREATE TABLE`, `CREATE INDEX`, `ALTER TABLE`, `DROP TABLE`, `INSERT`, `UPDATE`, `DELETE`, and transaction statements. One call may contain multiple SQL statements. SQL errors and constraint violations cause a native panic containing SQLite's error message. SQLite-originated failures also populate the generic external error state.

```flatl
db = dbsl.open(':memory:')
dbsl.exec(db, 'CREATE TABLE notes (id INTEGER PRIMARY KEY, body TEXT NOT NULL)')
dbsl.exec(db, "INSERT INTO notes (id, body) VALUES (1, 'hello')")
dbsl.exec(db, "UPDATE notes SET body = 'updated' WHERE id = 1")
dbsl.exec(db, 'DELETE FROM notes WHERE id = 1')
dbsl.close(db)
```

Use `prepare` and `bind` instead of concatenating program-supplied values into SQL.

## Error handling

DBSl failures are reported through the normal native panic mechanism. Without a modifier, a failing operation raises a PANIC with the FlatL operation as its reason. With `~`, the failure becomes logical failure and transfers to the associated indented `#or` handler (or explicit `#or` target).

For SQLite-originated failures from `dbsl.open`, `dbsl.close`, `dbsl.exec`, `dbsl.prepare`, `dbsl.bind`, `dbsl.step`, `dbsl.column`, and `dbsl.finalize`, DBSl also records a task-local external error when SQLite reports a non-OK result code. The generic `panic` accessors expose the message, provider (`sqlite3`), primary SQLite result code, and extended result code. The details remain available inside the `~` handler. FlatL argument, handle, type, and column-conversion errors remain ordinary DBSl native failures; they are not mislabeled as SQLite errors. See [External errors — `panicExt*`](../PANIC_EXTERNAL_ERRORS.md) for the complete API and lifecycle.

```flatl
use native dbsl
#main
  db = dbsl.open(':memory:')
  dbsl.exec(db, 'CREATE TABLE users (email TEXT UNIQUE)')
  dbsl.exec(db, \"INSERT INTO users VALUES ('same@example.test')\")
  ~ dbsl.exec(db, \"INSERT INTO users VALUES ('same@example.test')\")
    panicIsExt() -> isExt
    panicExtError() -> errorText
    panicExtErrCode() -> errorCode
    panicExtErrCode2() -> errorCode2
    panicExtErrSource() -> errorSource
    io.outln(errorCode2)
    io.outln(errorText)
  dbsl.close(db)
  OK
```

### `dbsl.prepare(db, sql)`

Compiles exactly one SQL statement and returns a statement handle.

- Use it for parameterized statements and queries that return rows.
- Multiple SQL statements in one `prepare` call are rejected. Use `exec` for a batch of statements that does not need row results.
- SQLite syntax/compile failures populate the generic external error state, including SQLite's primary and extended result codes.
- A statement must be finalized with `dbsl.finalize(stmt)` before its connection can be explicitly closed.
- Statements still active when the VM terminates are finalized automatically.

```flatl
db = dbsl.open(':memory:')
dbsl.exec(db, 'CREATE TABLE users (id INTEGER, name TEXT)')
stmt = dbsl.prepare(db, 'SELECT id, name FROM users ORDER BY id')
# Read rows with dbsl.step() and dbsl.column().
dbsl.finalize(stmt)
dbsl.close(db)
```

### `dbsl.bind(stmt, index, value)`

Binds one FlatL value to a parameter in a prepared statement and returns `true` on success.

- Parameter indexes are **one-based**, matching SQLite (`?1` is index `1`).
- Supported values: `null`, BOOL, NUMBER, and STRING.
- BOOL is bound as integer `0` or `1`.
- Integer-valued numbers use SQLite's 64-bit INTEGER storage; decimal numbers use REAL.
- Strings are bound as TEXT, including strings larger than FlatL's inline value capacity.
- LIST, OBJECT, and file values are rejected.

```flatl
db = dbsl.open(':memory:')
dbsl.exec(db, 'CREATE TABLE users (name TEXT, active INTEGER)')
stmt = dbsl.prepare(db, 'INSERT INTO users (name, active) VALUES (?, ?)')
dbsl.bind(stmt, 1, 'Ada')
dbsl.bind(stmt, 2, true)
dbsl.step(stmt)
dbsl.finalize(stmt)
dbsl.close(db)
```

### `dbsl.binds(stmt, values)`

Binds every element of a LIST to consecutive one-based parameter indexes (`1` → first element, `2` → second, and so on). Returns `true` on success. Each element follows the same type rules as `dbsl.bind`. If binding stops halfway through the list because of a type or index error, earlier parameters on that statement remain bound until you re-`prepare` or execute the statement.

Errors: `dbsl.binds.args`, `dbsl.binds.type` (second argument is not a LIST), `dbsl.binds.list`, `dbsl.binds.failed` (same underlying causes as `dbsl.bind`).

```flatl
params = [42, 12.75, true, false, "O'Brien", '', null]
dbsl.binds(stmt, params)
```

### `dbsl.step(stmt)`

Advances the prepared statement and returns a BOOL.

- `true`: the statement currently has a result row; read its columns with `dbsl.column`.
- `false`: the statement reached `SQLITE_DONE`; there are no more rows.
- For an `INSERT`, `UPDATE`, or `DELETE`, a successful step normally returns `false` because those statements do not produce result rows (unless they use a row-producing clause such as `RETURNING`).
- Call `step` again to advance to the next row. Completion does not implicitly reset the statement.
- SQLite execution errors cause a native panic and populate the generic external error state, including SQLite's primary and extended result codes.

```flatl
stmt = dbsl.prepare(db, 'SELECT 7')
row = dbsl.step(stmt)
value = dbsl.column(stmt, 0)
io.outln(value)
# Call step again for the next row, until it returns false.
dbsl.finalize(stmt)
```

### `dbsl.column(stmt, index)`

Reads a column from the current result row. The index is **zero-based**: the first selected column is `0`.

| SQLite storage class | FlatL value |
|---|---|
| `NULL` | `null` |
| `INTEGER` | NUMBER |
| `REAL` | NUMBER |
| `TEXT` | binary-safe STRING |
| `BLOB` | binary-safe STRING |

Read a column only after `dbsl.step(stmt)` returns `true`. Large TEXT/BLOB values are stored in the VM string pool; they are not limited to the inline string capacity.

```flatl
stmt = dbsl.prepare(db, "SELECT 7, 'Ada'")
row = dbsl.step(stmt)
id = dbsl.column(stmt, 0)
name = dbsl.column(stmt, 1)
io.outln(name)
dbsl.finalize(stmt)
```

### `dbsl.finalize(stmt)`

Finalizes a prepared statement, releases its SQLite resources, and returns `true` on success.

- Finalize statements when they are no longer needed, including after a query has returned all rows.
- Finalizing does not commit or roll back a transaction.
- If SQLite returns an error from finalization (for example, propagating an earlier statement execution error), the generic external error state is populated from the connection's SQLite diagnostic.
- Reusing an invalid or already-finalized statement handle causes a native panic.
- VM teardown automatically finalizes statements that remain active.

```flatl
stmt = dbsl.prepare(db, 'SELECT 1')
dbsl.step(stmt)
dbsl.finalize(stmt)
```

### Result metadata (`columnCount`, `columnName`, `columnNames`)

- Callable after `dbsl.prepare()`; metadata is fixed for the statement lifetime.
- `columnName` uses a **zero-based** index; invalid index → `dbsl.column.name.index`.
- `columnNames` returns an empty LIST when there are no result columns.
- Names come from SQLite (aliases, table columns, expression labels). Empty names are returned as `""`.

### Row helpers (`row`, `rowObj`)

- Each call performs **one** internal `dbsl.step()`. On `SQLITE_DONE`, returns **`null`** (not a panic).
- Cell types match `dbsl.column()`.
- `row` returns a LIST with one element per column, in order.
- `rowObj` maps column names to values. Duplicate display names (for example multiple `AS id` in one `SELECT`) use **last-wins** overwrite. Empty SQLite names use synthetic keys `$0`, `$1`, … in `rowObj` only.
- After `row` / `rowObj`, `dbsl.column(stmt, i)` may still read the same row without another `step`.
- Prefer either the classic `step` + `column` path or `row` / `rowObj` on a statement, not both interleaved.

Use `list.get` / `obj.get` (declare `use native list` / `use native obj`) to read LIST/OBJECT results.

### Write counters (`affectedRows`, `lastInsertId`)

- Both use the **connection** handle.
- Reflect the **most recent** successful `INSERT` / `UPDATE` / `DELETE` on that connection (`dbsl.exec`, or `step` / `row` / `rowObj` after a mutating prepared statement), including inside an explicit SQL transaction before `COMMIT`.
- Not a running total for the whole transaction unless you accumulate values yourself.

## Complete examples

The repository contains runnable examples:

| Example | What it demonstrates |
|---|---|
| [`examples/dbsl/01_memory_crud.fl`](../../examples/dbsl/01_memory_crud.fl) | In-memory schema, parameter binding, insert, select, update, delete and cleanup. |
| [`examples/dbsl/02_file_database.fl`](../../examples/dbsl/02_file_database.fl) | A file-backed database created at a filesystem path. |
| [`examples/dbsl/03_values_and_types.fl`](../../examples/dbsl/03_values_and_types.fl) | Binding NULL, BOOL, integer, REAL and TEXT; reading SQLite values. |
| [`examples/dbsl/04_transaction.fl`](../../examples/dbsl/04_transaction.fl) | Explicit SQL transaction control through `dbsl.exec`. |
| [`examples/dbsl/memory_crud.fl`](../../examples/dbsl/memory_crud.fl) | Browser-compatible in-memory CRUD example. |
| [`examples/dbsl/project_database.fl`](../../examples/dbsl/project_database.fl) | Browser-compatible file-backed project database example. |

FLEditor has separate browser-ready examples under `docs/fleditor_site/examples/dbsl/`. Its file-backed sample uses a relative project path. The resulting SQLite database is a project asset stored in IndexedDB and survives subsequent Runs; it is not an ordinary editable text file.

## Build and availability

`dbsl` is optional and is enabled by default in the repository's native and FLEditor WASM build configurations.

```sh
make dbsl=1 dbsl_compile=1       # bundle the SQLite amalgamation (native default)
make dbsl=1 dbsl_compile=0       # link system SQLite via pkg-config
make dbsl=0                      # omit dbsl from native build
make -f Makefile.wasm dbsl=1     # include SQLite in browser WASM
make -f Makefile.wasm dbsl=0     # omit SQLite from browser WASM
```

The bundled source is `external/sqlite/sqlite3.c`. The system-library mode requires the SQLite development package and `pkg-config` metadata.

## FLEditor SQLite project assets

FLEditor stores explicitly classified SQLite project assets in IndexedDB. Database classification is explicit metadata (`kind: "sqlite"`), never inferred from `.db`, `.sqlite`, `.sqldb`, or any other extension. A generic file with a database-looking extension remains a generic file unless created/imported as a SQLite asset.

Before a Run, explicitly tagged project databases are loaded into a private WASM workspace. After the Run, changed database bytes are committed to IndexedDB. `dbsl.open('relative-path.sqlite')` can create a new relative project database, which is registered during that Run. The asynchronous IndexedDB bridge runs at runtime boundaries; it is not a synchronous SQLite VFS. SQLite payloads are not copied through the generic project Base64/MEMFS snapshot.

The workspace also integrates with `fs.*` and `file.*` under the constraints documented in [FLEditor](../FLEDITOR.md) and [fs](./fs.md): registered SQLite files are visible to selected filesystem operations, open database/file handles are mutually exclusive, and removal of an open database is rejected. Native `dbsl.open(path)` behavior is unchanged.

## Named in-memory databases in FLEditor/WASM

In FLEditor/WASM, `dbsl.open(':mem:name:')` opens a SQLite in-memory database identified by `name`. The name is not a project path, never creates a MEMFS/IndexedDB project file, and is not shown in Project Explorer. Names accept ASCII letters, digits, `.`, `_`, and `-`. Reopening the same name during one runtime uses SQLite's shared in-memory URI identity; different names are isolated.

The Settings → DBSL → **Persistent memory** preference controls snapshots for these named databases only. When OFF (the default), each `:mem:name:` database is volatile and is discarded when the Run ends. When ON, FLEditor restores snapshots from IndexedDB before the next Run and saves databases used by the completed Run before leaving the runtime boundary. The DBSL settings list shows only saved named-memory databases and provides **Drop** to delete one snapshot. Turning Persistent memory OFF asks for confirmation and deletes all saved named-memory snapshots.

This preference does not affect project database files such as `orders.db`; those remain project assets managed through Project Explorer and project import/export. Native `dbsl.open(path)` behavior is unchanged.
