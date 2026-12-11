# Stage838 — DBSL WASM filesystem overlay for SQLite project assets

## Goal

Make explicitly tagged FLEditor SQLite project assets visible to FlatL `fs.*`
operations during a WASM run, without placing their bytes in the generic
`/fleditor` MEMFS tree or inferring type from file extensions.

## Implementation

- Added a bounded 2,048-entry project-path registry to `flat_dbsl_runtime`.
  FLEditor clears and repopulates it from explicit IndexedDB metadata before
  each run. A successful relative `dbsl.open(path)` registers newly-created
  project database paths during the same run; failed opens release any new
  registry reservation.
- Added C helpers to resolve registered paths to the private SQLite workspace,
  enumerate immediate SQLite children of a project directory, detect SQLite
  descendants, check whether a database connection is open, and unregister a
  removed database path.
- Updated the WASM `fs.*` module:
  - `exists` and `isFile` resolve explicit SQLite paths to the private workspace.
  - `listDir` merges ordinary MEMFS names with existing SQLite project database
    entries and keeps the result sorted and bounded by the existing 512-entry
    limit.
  - `isDir` observes the ordinary project parent directories created during
    SQLite workspace preparation.
  - `mkdir` rejects a path already reserved by a SQLite database.
  - `remove` removes a closed SQLite database from the private workspace,
    unregisters its path, rejects removal while the connection is open with
    `fs.remove.busy`, and prevents removal of directories containing database
    descendants.
- Updated runtime-boundary persistence to detect SQLite files removed during a
  run, delete their IndexedDB payload/metadata, and remove their project stubs
  and indexes. Newly-created database paths continue to be saved as explicit
  SQLite assets.
- Reordered FLEditor startup so generic project MEMFS hydration runs before the
  SQLite workspace preparation. SQLite bytes remain outside generic MEMFS
  snapshots.
- Exported only the two registry management functions required by the JS bridge
  (`clear` and `register`) from the WASM build. Native behavior remains unchanged.

## Boundaries

- The overlay is enabled only for Emscripten/WASM builds with `dbsl=1`; Native
  `fs.*` behavior is unchanged.
- Classification is metadata/registration based, never extension based.
- The separate `file.*` handle API is not routed to SQLite workspace paths in
  this stage. File-handle/DBSL mutual exclusion and Project Explorer mutations
  while a runtime is active remain separate work.
- The runtime still uses a whole-file private workspace; no OPFS or synchronous
  IndexedDB VFS is introduced.

## Verification

- Host compiler syntax checks for the Emscripten DBSl runtime and `mod_fs.c` with
  `-Wall -Wextra -Werror`, plus native syntax checks.
- Native `bin/run_tests fs --categ=default -v -e`: 15/15 passed.
- Native `bin/run_tests dbsl --categ=default -v -e`: 18/18 passed.
- `dbsl_fs_path_registry_test.c`: verifies path registration, private-path
  resolution, immediate directory listing, active-connection tracking, path
  removal, and unregister behavior using the vendored runtime source.
- `dbsl_runtime_storage_smoke.mjs`: verifies JS-side registration, workspace
  hydration, new database persistence, and removal reconciliation.
- Existing focused FLEditor storage/project smoke tests.
- No Emscripten build or real-browser SQLite/IndexedDB execution is claimed
  unless the toolchain/browser tests are actually run.
