# Stage826 — FLEditor Storage-aware Project Model

## Goal

Introduce an asynchronous file model that routes every file operation through the explicit per-file storage metadata established in Stage824/Stage825. The backend is never inferred from a filename or extension.

## Module

`docs/fleditor_site/js/fleditor-project-storage.js` is loaded after `fleditor-storage.js` and `fleditor-project.js`.

### Public API

- `listFiles(project, storage)` — returns the union of in-memory project paths and registry paths.
- `readFile(project, storage, path)` — reads `project.files[path]` for `storage: "project"`, or reads IndexedDB bytes and decodes them with the existing project byte decoder for `storage: "indexeddb"`.
- `writeFile(project, storage, path, value)` — updates the project model for project-backed files, or writes encoded bytes to IndexedDB for IndexedDB-backed files.
- `createFile(project, storage, path, value, backend)` — creates a project-backed file by default; `backend` may explicitly be `project` or `indexeddb`.
- `renameFile(project, storage, oldPath, newPath)` — moves metadata and project-backed values; IndexedDB rename preserves its stable `storageId` and payload.
- `copyFile(project, storage, sourcePath, destinationPath)` — project-backed copies duplicate the project value; IndexedDB copies create an independent IndexedDB identity and payload.
- `deleteFile(project, storage, path)` — removes the project value and registry metadata, and removes IndexedDB payload only when the metadata says IndexedDB.
- `syncToMemfs(Module, project, storage)` — overlays IndexedDB-backed files onto the project-backed file set and synchronizes the combined view to WASM MEMFS.
- `syncMemfsChangesToStorage(Module, project, storage, beforeBytesMap)` — routes changed MEMFS files back to their metadata-selected backend; new runtime files default to project storage.

## Runtime integration

- FLEditor's WASM run path now awaits storage-aware MEMFS hydration.
- Runtime-produced file changes are routed back through the storage-aware model.
- The byte/text conversion continues to use the existing `FleditorProject` codecs, preserving binary wrappers and text-format handling.
- If IndexedDB is unavailable, the existing project-only MEMFS path remains the fallback.

## Compatibility boundaries

- Existing `project.files` remains the project-backed payload store.
- Existing project JSON version remains unchanged; no project migration or extension-based inference is introduced.
- Project Explorer and direct synchronous editor lookups are not migrated in this stage. The new asynchronous API is the storage boundary for subsequent UI integration.
- No OPFS or unrelated import/export redesign is included.

## Tests

`node test/fleditor/storage_aware_project_model.mjs`

Covers project and IndexedDB read/write/create/copy/rename/delete, stable identity on rename, independent identity on copy, path traversal rejection, MEMFS hydration, and routing runtime writes back to IndexedDB without adding payloads to `project.files`.
