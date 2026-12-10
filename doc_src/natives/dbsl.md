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

Closes the connection identified by the handle and returns `true`. An invalid or already-closed handle causes a native panic. SQLite may reject closing a connection while statements are still active; statement support is introduced in a later stage.

Connections belong to the VM that opened them. Any connection still open when that VM terminates is closed automatically. Handles are not portable between VMs.

## Example

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.close(db)
  OK
```

This stage implements only connection open/close and lifecycle cleanup. Prepared statements, binding, query execution, transactions, and result columns are subsequent work.
