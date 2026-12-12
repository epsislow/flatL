# Native module `dblm`

LMDB-backed ordered key/value storage. `dblm` is independent from `dbsl` (SQLite) and uses the vendored LMDB 0.9.90 engine in `external/lmdb/liblmdb/`.

Declare before use:

```flat
use native dblm
```

The key/value layer stores binary-safe FlatL STRING values. Use the `bytes` module when constructing or inspecting binary payloads; values are not automatically parsed as JSON. JSON is an application convention and is used by the later `find`/`JSON_QUERY` API.

## Environment lifecycle

### `dblm.open(path)`

Opens an LMDB environment and returns a numeric handle. `path` identifies an **environment directory**, not a SQLite-style database file. The directory is created when it does not exist. The default LMDB database (`MDB_dbi` 0) is used by this first API slice. `:memory:` is not supported by LMDB.

Multiple FlatL handles opened for the same canonical directory in one process share one underlying `MDB_env`, because LMDB does not permit opening the same environment more than once in a process. Each handle must still be closed independently.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.close(db)
  OK
```

### `dblm.close(db)`

Releases a handle and returns `true`. Environments still referenced by another `dblm.open()` handle remain open. Any handles left open when their VM terminates are closed automatically.

## Key/value operations

Keys must be non-empty STRING/BYTES values and must fit LMDB's configured maximum key length. Values may be empty and may contain arbitrary bytes, including NUL. The module copies values into FlatL-owned memory before ending the read transaction; no LMDB-mapped pointer escapes its transaction.

| Function | Signature | Returns | Behavior |
|---|---|---|---|
| `dblm.get` | `dblm.get(db, key)` | STRING or `null` | Read a value; missing keys return `null`. |
| `dblm.set` | `dblm.set(db, key, value)` | BOOL | Insert or replace a value. |
| `dblm.del` | `dblm.del(db, key)` | BOOL | Delete a key; returns `false` if it did not exist. |
| `dblm.has` | `dblm.has(db, key)` | BOOL | Test key existence. |
| `dblm.count` | `dblm.count(db)` | NUMBER | Count all records in the default database. |
| `dblm.sync` | `dblm.sync(db)` | BOOL | Force environment data to stable storage. |

Each convenience write uses one LMDB write transaction; each read uses a read-only transaction. LMDB's normal durability defaults are retained: `MDB_WRITEMAP` and `MDB_NOSYNC` are not enabled.

## Explicit transactions

`dblm.begin(db, mode?)` opens an explicit transaction and returns a transaction handle. `mode` is `"write"` (the default) or `"read"`. The existing KV functions accept either a database handle or a transaction handle as their first argument, so the same `get`, `set`, `del`, `has`, and `count` operations can be grouped atomically:

- `dblm.commit(tx)` commits and releases the transaction.
- `dblm.abort(tx)` rolls back and releases the transaction.
- `dblm.begin(db, "read")` creates a stable read snapshot. Writes through that handle are rejected.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  tx = dblm.begin(db, 'write')
  dblm.set(tx, 'product/101', '{"stock":12}')
  dblm.set(tx, 'product/102', '{"stock":8}')
  dblm.commit(tx)

  read_tx = dblm.begin(db, 'read')
  first = dblm.get(read_tx, 'product/101')
  dblm.commit(read_tx)
  dblm.close(db)
  OK
```

Transaction handles are bound to the FlatL task and OS thread that created them. They cannot be transferred to another task/thread. Keep write transactions short and do not yield or wait while one is open: LMDB serializes writers per environment. A second write transaction on the same environment and OS thread is rejected instead of deadlocking. An active transaction holds its own environment reference, so closing the originating DB handle does not invalidate it. Any uncommitted transactions are aborted automatically when the owning VM/task is destroyed, including normal completion, panic and cancellation cleanup.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.set(db, 'product/101', '{"name":"Keyboard","stock":12}')
  value = dblm.get(db, 'product/101')
  io.outln(value)
  io.outln(dblm.count(db))
  dblm.sync(db)
  dblm.close(db)
  OK
```

## Error handling and lifecycle

Invalid handles, invalid argument types, empty keys, and key lengths beyond LMDB's limit produce a `dblm.*` native failure. Errors returned by LMDB populate the generic external-error API with provider `lmdb` and the LMDB result code.

The process-wide environment registry prevents duplicate `mdb_env_open()` calls for the same canonical path across FlatL VMs/tasks. Handles are reference-counted; the underlying environment closes when the final handle is released.

## Build and availability

The module is enabled by default in native and WASM builds and can be omitted with `dblm=0`:

```sh
make dblm=1                 # native, bundled LMDB
make dblm=0                 # native without LMDB
make -f Makefile.wasm dblm=1
make -f Makefile.wasm dblm=0
```

The current WASM build compiles the same LMDB implementation. FLEditor-specific IndexedDB persistence/export for LMDB environment directories is a separate follow-up; this module does not classify LMDB files as SQLite project assets.

## Planned follow-up APIs

Cursor handles, key selectors, `dblm.find(db, keysSelector, query, limit, offset)`, and full-match `dblm.count(db, keysSelector, query)` are later integration steps. `find` will reuse FlatL's existing `JSON_QUERY` evaluator. They are not part of this API slice yet.
