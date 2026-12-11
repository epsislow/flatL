# Stage836 — DBSL WASM SQLite runtime lifecycle bridge

## Goal

Connect explicitly tagged FLEditor SQLite project assets to the existing public
`dbsl.open(path)` API in browser WASM without changing Native behavior or using
IndexedDB as a synchronous SQLite VFS.

## Design

- Before each FLEditor run, enumerate project metadata with `kind: "sqlite"` and
  load those payloads into a private WASM filesystem rooted at
  `/__flatl_sqlite__/`.
- Configure a small DBSl runtime path-prefix hook so relative `dbsl.open(path)`
  paths resolve inside that private workspace. The public FlatL API is unchanged.
- Keep IndexedDB access asynchronous and outside SQLite calls: load before run,
  save after the runtime has completed and DBSl connections have been destroyed.
- Persist existing database assets by their metadata identity; create new
  IndexedDB SQLite assets for new files created under the private workspace.
- Ignore SQLite journal/WAL/SHM sidecars as independent project assets.
- Keep SQLite bytes out of generic `project.files` Base64 hydration and generic
  project MEMFS synchronization. The project model retains lightweight stubs.
- Preserve Native path handling. The prefix hook is used by FLEditor WASM only.

## Changes

- Added `flat_dbsl_set_path_prefix()` to `flat_dbsl_runtime` and exported it from
  the WASM build when `dbsl=1`. Relative paths are prefixed only in Emscripten
  builds; colon-prefixed special names and absolute paths retain their existing
  behavior. While the prefix is active, relative `.` and `..` path segments are
  rejected to prevent workspace escape.
- Added `docs/fleditor_site/js/fleditor-dbsl-storage.js` with `prepare`, `persist`,
  `clearPathPrefix`, and workspace enumeration operations.
- Integrated the bridge around FLEditor `onRun()` and made it save after the run
  even when program execution reports a failure. The path prefix is cleared on
  normal completion and on surrounding run errors.
- Updated storage-aware project hydration/persistence so explicitly tagged
  SQLite files remain stubs and do not enter generic Base64/MEMFS snapshots.
- Kept ordinary project files named `.db`/`.sqlite` out of the SQLite backend;
  only explicit SQLite metadata is loaded.

## Boundaries / follow-up

- This is a whole-file workspace: large databases consume WASM memory while a
  run is active.
- Stage836 itself does not make FlatL filesystem operations operate on the
  IndexedDB backend. Stage838 later adds the `fs.*` overlay for explicitly tagged
  SQLite assets. The separate `file.*` handle API and active-connection-aware
  Project Explorer rename/delete coordination remain unfinished.
- The bridge persists new files discovered in the private workspace. A collision
  with an ordinary project file is rejected during persistence; the ordinary
  project payload is not overwritten.
- Browser IndexedDB concurrency and a real Emscripten SQLite run still require
  browser-side validation.

## Verification

- `node --check` for the modified FLEditor scripts and smoke tests.
- `node test/fleditor/dbsl_runtime_storage_smoke.mjs` for load/save, new database
  creation, nested paths, and sidecar exclusion.
- `node test/fleditor/storage_aware_project_model.mjs` for SQLite exclusion from
  generic project MEMFS and localStorage persistence.
- Existing focused FLEditor storage/project smoke tests.
- Host C syntax checks for the DBSl runtime with and without the Emscripten path
  resolver enabled.
- Emscripten build and real-browser IndexedDB/SQLite execution are not claimed
  unless the toolchain/browser tests are actually run.
