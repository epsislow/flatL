# Stage 825 — Stable project identity and storage metadata migration

## Status

Implemented. This stage connects the Stage 824 storage registry to the existing
FLEditor project model and startup path. It does not change Project Explorer or
project import/export.

## Changes

- Added a stable `projectId` to every new project.
- Persisted `projectId` in the existing `flatl-fleditor-project` localStorage record.
- Migrated existing version-1 project records without an ID by generating an ID
  and immediately persisting it. Subsequent loads retain the same ID.
- Migrated the legacy source-only `flatl-fleditor-source` record through the
  existing compatibility path; the resulting project receives and persists an ID.
- Added `FleditorProject.ensureStorageMetadata(project, storage)`.
  - Opens the supplied storage adapter.
  - Registers every existing project file as `storage: "project"` when no metadata
    exists.
  - Preserves existing metadata, including `storage: "indexeddb"` and its `storageId`.
  - Is idempotent and reports registered/existing counts.
- Wired this initialization into FLEditor startup after the initial example hydration
  and before the editor is initialized.
- If IndexedDB is unavailable or initialization fails, startup logs a warning and
  retains the existing project filesystem behavior. It does not erase or reclassify
  project content.
- Updated script cache versions.

## Compatibility and boundaries

- The persisted project schema remains version 1; `projectId` is an additive field.
- Existing `files`, `dirs`, `openPath`, MEMFS behavior, and localStorage project
  payloads remain unchanged.
- Storage metadata is initialized only for paths present in `project.files`.
- Existing IndexedDB metadata is never downgraded to project storage.
- No extension-based backend inference is introduced.
- No Project Explorer, rename/copy/delete UI, DBSL integration, or ZIP import/export
  behavior is changed in this stage.

## API

```js
const project = FleditorProject.loadProject();
const storage = new FleditorStorage.IndexedDbFileStorage();
const report = await FleditorProject.ensureStorageMetadata(project, storage);
// { registered, existing, projectId }
```

## Tests

Run:

```sh
node test/fleditor/storage_project_migration.mjs
node test/fleditor/storage_registry_smoke.mjs
node test/fleditor/project_smoke.mjs
node test/fleditor/project_archive_smoke.mjs
```

The migration test verifies new project IDs, persistence across reloads, migration
of old project and source-only records, registration of project-backed files,
preservation of pre-existing IndexedDB metadata, and idempotence.
