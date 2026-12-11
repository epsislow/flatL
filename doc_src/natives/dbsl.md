# dbsl

`dbsl` is the SQLite database driver. The same FlatL API is available in Native and browser WASM builds. FLEditor WASM supports in-memory databases and project SQLite assets persisted through IndexedDB at runtime boundaries.

## Build

WASM builds bundle the same SQLite amalgamation: `make -f Makefile.wasm dbsl=1`.
Use `dbsl=0` to omit the module. In FLEditor, relative project database paths use a private WASM workspace that is loaded from and saved to IndexedDB around each run. `:memory:` remains an in-memory database.


SQLite can be bundled from `external/sqlite/sqlite3.c` (default), or linked from the system development package:

- `make dbsl=1 dbsl_compile=1` — compile the bundled SQLite amalgamation.
- `make dbsl=1 dbsl_compile=0` — use `pkg-config sqlite3` and the system SQLite library.
- `make dbsl=0` — omit the module.
- `make -f Makefile.wasm dbsl=1` — bundle SQLite for browser WASM.
- `make -f Makefile.wasm dbsl=0` — omit it from browser WASM.

## API in this stage

### `dbsl.open(path)`

Opens a database and returns a numeric connection handle. Native passes the path directly to SQLite. In FLEditor WASM, relative paths are resolved inside the private SQLite workspace; `:memory:` creates an in-memory database. Opening an explicitly registered project SQLite path while a `file.*` handle owns it fails with `dbsl.path.busy`. A filesystem path is opened read/write and created if it does not exist. File extensions are unrestricted.

### `dbsl.close(db)`

Closes the connection identified by the handle and returns `true`. An invalid or already-closed handle causes a native panic. SQLite may reject closing a connection while statements are still active.

### `dbsl.exec(db, sql)`

Executes one or more SQL statements without returning rows and returns `true` on success. SQL errors cause a native panic containing SQLite's error message. Use this for schema changes and statements such as `INSERT`, `UPDATE`, and `DELETE`.

### `dbsl.prepare(db, sql)`

Compiles a single SQL statement and returns a numeric statement handle. Multiple SQL statements in one `prepare` call are rejected. A prepared statement can be parameterized with `bind`, executed with `step`, read with `column`, and released with `finalize`. Any statement still active when the VM terminates is finalized automatically. A connection with active statements cannot be explicitly closed until those statements are finalized.

### `dbsl.bind(stmt, index, value)`

Binds a FlatL value to a SQLite parameter. Parameter indexes are **one-based**, matching SQLite. Supported values are `null`, booleans (bound as integer 0/1), numbers (integer storage is bound as a 64-bit integer; decimal storage as REAL), and strings (bound as TEXT, including strings larger than the inline value capacity). Lists, objects, and file values are rejected. Returns `true` on success.

### `dbsl.step(stmt)`

Advances a prepared statement. Returns `true` when a row is available and `false` when the statement reaches `SQLITE_DONE`. SQLite errors cause a native panic. Call `step` again to advance to the next row; there is no implicit reset after completion.

### `dbsl.column(stmt, index)`

Reads a column from the current row. Column indexes are **zero-based**. SQLite `NULL` maps to FlatL `null`, INTEGER and REAL map to numbers, and TEXT and BLOB map to binary-safe FlatL strings. Large strings are stored in the VM string pool. FlatL quoted string literals used as SQL or bind values may exceed the inline string capacity; they are parsed into pooled strings. A column should be read after `step` returns `true`.

### `dbsl.finalize(stmt)`

Finalizes a prepared statement and returns `true`. Reusing a finalized or invalid statement handle causes a native panic. Finalizing does not commit or roll back a transaction.

Connections belong to the VM that opened them. Any connection still open when that VM terminates is closed automatically. Handles are not portable between VMs.

## Schema creation and CRUD

Use `dbsl.exec(db, sql)` for DDL and non-row SQL. This includes `CREATE TABLE`,
`CREATE INDEX`, `ALTER TABLE`, `DROP TABLE`, `INSERT`, `UPDATE`, `DELETE`, and
transaction statements. SQLite syntax and constraint behavior are preserved;
DBSl does not add an ORM or a separate table-definition API. Use prepared
statements and `dbsl.bind` for values supplied by the program rather than
concatenating values into SQL strings.

Example schema:

```sql
CREATE TABLE users (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  name TEXT NOT NULL,
  email TEXT UNIQUE,
  age INTEGER DEFAULT 18 CHECK (age >= 0)
);
```

`CREATE TABLE IF NOT EXISTS` is also supported by SQLite. DDL errors and
constraint violations are reported as native panics. `dbsl.exec` can execute
multiple SQL statements, while `dbsl.prepare` accepts exactly one statement.

## Example

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.exec(db, 'CREATE TABLE users (id INTEGER PRIMARY KEY, name TEXT NOT NULL)')
  dbsl.close(db)
  OK
```

A complete parameterized CRUD example is available at
`examples/native/dbsl_crud.fl`.

This stage implements connection management, SQL execution, prepared statements, parameter binding, row stepping, column access, and explicit statement finalization.


## FLEditor SQLite project assets

FLEditor's IndexedDB storage adapter now supports explicitly classified SQLite
project assets. The asset kind is recorded as `kind: "sqlite"` in storage
metadata; it is never inferred from the filename extension. A generic file named
`orders.db` or `orders.sqlite` remains a generic file unless it is explicitly
created as a SQLite database asset.

Project SQLite assets are loaded from IndexedDB into a private WASM filesystem
before a FLEditor run. The existing `dbsl.open(path)` call resolves relative
project paths inside that workspace; after the run, database files are written
back to their IndexedDB records. This uses an explicit `kind: "sqlite"`
metadata marker and never infers database status from a filename extension.

IndexedDB is not used as a synchronous SQLite VFS: the bridge performs
asynchronous load/save at runtime boundaries. SQLite payloads are excluded from
the generic project Base64/MEMFS snapshot. Project Explorer now treats SQLite assets as database files rather than editable
text/binary stubs. The dedicated **Import SQLite** action validates the SQLite
header and stores the bytes in IndexedDB; individual download and project ZIP
export read the real database bytes. ZIP storage manifests carry an explicit
`kind: "sqlite"` marker (manifest version 2), while version 1 manifests remain
readable. Import never classifies a database from its extension.

Rename preserves the SQLite kind and storage identity. Copy creates an
independent database payload. File and recursive folder deletion remove the
associated metadata and payload together in a single IndexedDB transaction.
Ordinary file writes cannot overwrite a SQLite asset through the generic editor
path.

In FLEditor/WASM, explicitly tagged project databases are also registered in a
small `fs.*` overlay. `fs.exists`, `fs.isFile`, and `fs.listDir` can see them;
`fs.remove` removes a closed database and its IndexedDB record is reconciled
when the runtime finishes. An open database cannot be removed (`fs.remove.busy`),
and directories containing database files remain non-empty. A new relative path
opened with `dbsl.open(path)` is registered during that run and becomes visible
to these `fs.*` operations immediately. Ordinary `.db` files are not included.
The Native `dbsl.open(path)` and filesystem behavior are unchanged. In FLEditor/WASM,
`file.*` handles can access the same private workspace bytes after the DBSL
connection is closed. An exclusive lease prevents simultaneous DBSL connections
and `file.*` handles on the same path; `dbsl.open()` while a file handle is open
fails with `dbsl.path.busy`, and file opens while DBSL is connected fail with the
corresponding `file.<open-function>.busy` reason. `fs.remove()` also refuses a
file handle lease. Raw `file.*` writes are committed at runtime shutdown only if
the resulting bytes retain a valid SQLite header.
