# Stage853 — DBSL named-memory persistence and Settings

## Goal

Complete the FLEditor/WASM lifecycle for `dbsl.open(':mem:name:')` without turning named memory databases into project files.

## Agreed behavior

- `:mem:name:` always identifies a SQLite in-memory database. It never creates a MEMFS file, private project workspace file, project metadata entry, or Project Explorer item.
- Names accept ASCII letters, digits, `.`, `_`, and `-`, with a maximum length of 120 characters.
- Same-name opens within a runtime share one SQLite in-memory database; different names are isolated.
- `Settings → DBSL → Persistent memory` defaults to OFF.
- OFF: no snapshots are restored or saved. The database exists only during the current Run. Turning the setting OFF asks for confirmation and deletes existing named-memory snapshots.
- ON: FLEditor restores snapshots from IndexedDB before executing the program and saves snapshots after VM teardown, before the next Run.
- The DBSL settings list contains only saved `:mem:name:` databases. `Drop` removes the selected snapshot. It is not a Project Explorer operation.
- Project DB files such as `orders.db` remain project assets. The Persistent memory preference never affects their storage or lifecycle.
- Native `dbsl.open(path)` behavior is unchanged.

## Implementation

- Add a dedicated IndexedDB `namedMemoryDatabases` object store (schema version 3), separate from project file metadata and payload stores.
- Add a C/WASM snapshot bridge in `flat_dbsl_runtime.c`:
  - stage serialized snapshots before the run;
  - deserialize a staged snapshot when the corresponding named-memory database is opened;
  - serialize named-memory databases during explicit close and VM teardown, before SQLite connections are destroyed;
  - expose count/name/size/copy functions for the JavaScript host to persist after VM teardown.
- Use SQLite `sqlite3_serialize` / `sqlite3_deserialize`; allocate deserialization buffers with SQLite's allocator because `SQLITE_DESERIALIZE_FREEONCLOSE` transfers ownership to SQLite.
- Enable SQLite shared-cache support in the WASM build because the same-name URI uses `cache=shared`.
- Add the DBSL settings toggle, persistent database list, and per-database Drop action.
- Keep named-memory data outside the generic MEMFS snapshot and all project import/export paths.

## Verification

- Native DBSl suite remains unchanged and green.
- Node smoke test covers restore staging, snapshot extraction/save, and volatile mode.
- Static syntax check compiles the `__EMSCRIPTEN__` branch of `flat_dbsl_runtime.c` against the bundled SQLite headers.
- Full browser/WASM runtime verification requires an Emscripten build and browser run; this environment does not provide `emcc`.

The focused C runtime regression is `test/fleditor/dbsl_named_memory_runtime_test.c`; it exercises same-name close/reopen, different-name isolation, staged IndexedDB restore, and teardown snapshots. It is compiled with the bundled SQLite amalgamation and `-D__EMSCRIPTEN__` so the WASM-only bridge is exercised on a native test host.
