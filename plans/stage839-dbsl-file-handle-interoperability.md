# Stage839 — DBSL and `file.*` handle interoperability

## Goal

Route `file.*` operations for explicitly tagged SQLite project assets to the
same private WASM workspace used by `dbsl.open(path)`, while preventing concurrent
access through DBSL and raw file handles.

## Implementation

- Extended `FlatFileSlot` with an optional project-overlay path identity and
  accessors. The identity is retained for the handle lifetime and freed on close
  or file-table teardown.
- `mod_file.c` resolves explicit SQLite project paths before opening a file
  handle. Such handles open the private workspace path, not the generic project
  stub. Ordinary paths retain the existing `flat_file_open()` behavior.
- Added an exclusive lease to the DBSL project-path registry. A `file.*` handle
  cannot open a path with a live DBSL connection or another file handle; a
  `dbsl.open()` cannot open a path with a live file handle.
- `file.close()` releases the lease after successfully closing the stream. VM
  teardown clears remaining file leases before `FlatFileTable` destruction.
- `fs.remove()` now rejects both DBSL connections and `file.*` leases.
- Existing runtime-boundary persistence writes modified workspace bytes through
  the SQLite storage adapter, which validates the SQLite header before replacing
  the IndexedDB payload.
- Updated `file`, `dbsl`, and `fs` documentation and the FLEditor integration
  smoke test.

## Boundaries

- Only metadata-registered SQLite project assets are routed. No extension-based
  classification is introduced.
- Native file and DBSL behavior remains unchanged.
- `file.*` does not create an IndexedDB SQLite asset from an unregistered path;
  use the existing explicit database-asset creation/import path or `dbsl.open()`.
- The private workspace remains whole-file and synchronous during a run. No
  OPFS or synchronous IndexedDB VFS is added.
- Project Explorer mutations during an active run and `:mem:name` persistence
  remain separate work.

## Verification

- Host compiler syntax checks for the Emscripten DBSL runtime, `mod_file.c`,
  `mod_fs.c`, and shared file-table implementation with `-Wall -Wextra -Werror`.
- C path-registry test covers DBSL-open/file-open conflict in both directions,
  duplicate file-handle rejection, unregister protection, runtime-teardown lease
  release, and path registry removal. A separate file-table test verifies that
  project-path identity is retained while a handle is live and cleared on close.
- Existing FLEditor storage/project smoke tests and Native `fs`/`dbsl`/`file`
  suites are rerun: `file` 21/21, `fs` 15/15, `dbsl` 18/18.
- No Emscripten build or real-browser execution is claimed unless actually run.
