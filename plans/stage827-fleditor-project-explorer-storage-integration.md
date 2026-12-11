# Stage827 — FLEditor Project Explorer Storage Integration

## Goal

Connect the Stage824/Stage825 storage registry and Stage826 asynchronous storage-aware project model to the actual FLEditor editor and Project Explorer. Backend selection remains explicit metadata; extensions do not determine storage.

## Project model and persistence

- `project.files` remains the synchronous in-memory view used by existing editor widgets, file-tree rendering, code map, project ZIP export, and WASM tooling.
- IndexedDB-backed files are hydrated into `project.files` as an editor cache during startup.
- `project.indexedDbPaths` records which cached paths are IndexedDB-backed. The project JSON persists this path list and `openPath`, but excludes IndexedDB payload values from `files`.
- `FleditorProject.loadProject()` preserves an `openPath` that is present in `indexedDbPaths`, even before IndexedDB hydration completes.
- `FleditorProjectStorage.persistProject()` checks the metadata registry, writes changed IndexedDB-backed cache values to IndexedDB, and serializes only project-backed payloads into localStorage. A per-project cache avoids rewriting unchanged large IndexedDB payloads. The path list is refreshed from authoritative metadata.
- Startup initializes metadata, hydrates IndexedDB files, and persists the normalized metadata path list before creating the editor surface.

## Project Explorer and editor integration

- New File offers an explicit storage backend selector: Project storage (default) or IndexedDB. The IndexedDB option is disabled when the adapter is unavailable.
- IndexedDB-backed files appear in the same Project Explorer tree and carry a small `IDB` marker and tooltip.
- Opening files uses the storage-aware read path if a file is not already hydrated.
- Save, editor flush, CSV/JSONL/binary saves, and implicit saves before WASM execution route through the storage-aware persistence queue.
- Project Explorer file actions include rename, copy, and delete. The New File dialog allows an explicit IndexedDB backend choice (Project storage remains the default). Each action preserves the metadata contract: rename preserves `storageId`; copy creates an independent IndexedDB identity; delete removes payload only for IndexedDB-backed records.
- Folder deletion removes all descendant metadata/payloads through a batch operation.

## Project replacement and cleanup

- Empty Project and ZIP replace create a new project identity and remove the previous project's IndexedDB records when the adapter is available.
- Reset Project already creates a new project identity and now cleans up the previous identity's IndexedDB records.
- ZIP merge keeps the existing backend metadata for conflicts; newly added paths are registered as project-backed during persistence.
- ZIP export continues to use the hydrated in-memory view, so IndexedDB-backed files are included in export selections.

## WASM / MEMFS

Stage826 MEMFS hydration and change routing remain in place. Runtime-created files default to project storage. Runtime changes to IndexedDB-backed paths update IndexedDB while retaining the editor cache for synchronous UI consumers.

## Compatibility

- Project format version remains `1`.
- Existing project-backed files remain in localStorage as before.
- IndexedDB payloads are not duplicated into localStorage project JSON.
- The default backend for newly created files remains Project storage.
- No OPFS or extension-based backend inference is introduced.

## Tests

- `node test/fleditor/storage_aware_project_model.mjs`
- `node test/fleditor/storage_explorer_integration_smoke.mjs`
- `node test/fleditor/storage_registry_smoke.mjs`
- `node test/fleditor/storage_project_migration.mjs`
- `node test/fleditor/project_smoke.mjs`
- `node test/fleditor/project_archive_smoke.mjs`
- `node test/fleditor/hex_project_smoke.mjs`

All listed tests pass. JavaScript syntax checks pass for the storage adapter, project model, storage-aware facade, FLEditor main script, and the storage-aware model test.
