# Stage835 — DBSL SQLite database assets in FLEditor IndexedDB

## Goal

Establish explicit, durable metadata for SQLite project database assets in the
existing FLEditor IndexedDB storage adapter. This is the storage foundation for
the later WASM `dbsl.open(path)` persistence bridge.

## Decisions preserved

- The public FlatL API remains `dbsl.open(path)`.
- Database classification is explicit metadata (`kind: "sqlite"`), never inferred
  from `.db`, `.sqlite`, `.sqldb`, or any other extension.
- SQLite project assets use the existing per-project IndexedDB payload store and
  stable `storageId` identity.
- Project database files remain distinct from named in-memory databases.
- No OPFS, no project-wide filesystem migration, and no change to the Native
  SQLite open behavior.

## Changes

- Extended IndexedDB metadata with optional `kind: "sqlite"`. Legacy IndexedDB
  files without `kind` remain ordinary generic files.
- Added explicit storage adapter operations:
  - `createSqliteDatabaseFile(projectId, path, bytes?)`
  - `listSqliteDatabaseFiles(projectId)`
  - `readSqliteDatabaseFile(projectId, path)`
  - `writeSqliteDatabaseFile(projectId, path, bytes)`
- SQLite payload creation/writes accept an empty payload for a newly-created
  database, or a payload with the SQLite file signature. Non-empty invalid
  payloads are rejected.
- Preserved the SQLite kind through rename, independent copy, payload writes,
  orphan inspection, and orphan restore.
- Added regressions proving that file extensions do not classify a file:
  ordinary project `*.db` and generic IndexedDB `*.sqlite` files remain
  non-SQLite unless explicitly created as a SQLite database asset.
- Bumped the FLEditor storage adapter cache version.

## Boundary of this stage

This stage does **not** yet connect the C SQLite VFS to IndexedDB. In particular,
`dbsl.open(path)` in browser WASM is not yet guaranteed to load an IndexedDB
project database, and SQLite changes are not yet snapshotted back to IndexedDB
at runtime boundaries. Those require the next integration stage, which must
respect the asynchronous nature of IndexedDB and avoid routing database payloads
through the generic Base64 project snapshot.

## Verification

- `node --check` for the modified storage adapter and smoke tests.
- `node test/fleditor/storage_registry_smoke.mjs`
- `node test/fleditor/storage_aware_project_model.mjs`
- `node test/fleditor/storage_explorer_integration_smoke.mjs`
- `node test/fleditor/project_archive_smoke.mjs`
- `node test/fleditor/storage_project_migration.mjs`
- `node test/fleditor/project_smoke.mjs`
- `node test/fleditor/hex_project_smoke.mjs`

No Emscripten build or real-browser SQLite persistence test is claimed by this
stage.
