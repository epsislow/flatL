# dbsl

`dbsl` is the native SQLite database driver. It is currently available only in the native toolchain; WASM support is planned for a later stage.

## Build

SQLite can be bundled from `external/sqlite/sqlite3.c` (default), or linked from the system development package:

- `make dbsl=1 dbsl_compile=1` — compile the bundled SQLite amalgamation.
- `make dbsl=1 dbsl_compile=0` — use `pkg-config sqlite3` and the system SQLite library.
- `make dbsl=0` — omit the module.

## API in this stage

### `dbsl.open(path)`

Opens a database and returns a numeric connection handle. The path is passed directly to SQLite. `:memory:` creates an in-memory database; a filesystem path is opened read/write and created if it does not exist. File extensions are unrestricted.

### `dbsl.close(db)`

Closes the connection identified by the handle and returns `true`. An invalid or already-closed handle causes a native panic. SQLite may reject closing a connection while statements are still active.

### `dbsl.exec(db, sql)`

Executes one or more SQL statements without returning rows and returns `true` on success. SQL errors cause a native panic containing SQLite's error message. Use this for schema changes and statements such as `INSERT`, `UPDATE`, and `DELETE`.

### `dbsl.prepare(db, sql)`

Compiles a single SQL statement and returns a numeric statement handle. Multiple SQL statements in one `prepare` call are rejected. A prepared statement can be parameterized with `bind`, executed with `step`, read with `column`, and released with `finalize`. Any statement still active when the VM terminates is finalized automatically. A connection with active statements cannot be explicitly closed until those statements are finalized.

### `dbsl.bind(stmt, index, value)`

Binds a FlatL value to a SQLite parameter. Parameter indexes are **one-based**, matching SQLite. Supported values are `null`, booleans (bound as integer 0/1), numbers (integer storage is bound as a 64-bit integer; decimal storage as REAL), and strings (bound as TEXT). Lists, objects, and file values are rejected. Returns `true` on success.

### `dbsl.step(stmt)`

Advances a prepared statement. Returns `true` when a row is available and `false` when the statement reaches `SQLITE_DONE`. SQLite errors cause a native panic. Call `step` again to advance to the next row; there is no implicit reset after completion.

### `dbsl.column(stmt, index)`

Reads a column from the current row. Column indexes are **zero-based**. SQLite `NULL` maps to FlatL `null`, INTEGER and REAL map to numbers, and TEXT and BLOB map to binary-safe FlatL strings. Large strings are stored in the VM string pool. A column should be read after `step` returns `true`.

### `dbsl.finalize(stmt)`

Finalizes a prepared statement and returns `true`. Reusing a finalized or invalid statement handle causes a native panic. Finalizing does not commit or roll back a transaction.

Connections belong to the VM that opened them. Any connection still open when that VM terminates is closed automatically. Handles are not portable between VMs.

## Example

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.close(db)
  OK
```

This stage implements connection management, SQL execution, prepared statements, parameter binding, row stepping, column access, and explicit statement finalization.
