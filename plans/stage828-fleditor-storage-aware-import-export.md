# Stage828 — FLEditor storage-aware project import/export

## Goal

Preserve explicit per-file storage backend metadata when exporting and importing ZIP projects, while remaining compatible with older ZIP archives that have no storage manifest.

## Decisions

- ZIP exports include `.flatl/project-storage.json`, a versioned manifest mapping each exported path to `project` or `indexeddb`.
- The manifest is metadata only; it is not shown as a project file and cannot be used as a normal project path.
- ZIP archives without the manifest remain supported and import all entries as `project` storage.
- Export reads IndexedDB-backed payload bytes directly from IndexedDB, preserving binary payloads without converting them through editor values.
- On replace, imported files are built under a fresh project identity. The previous project's IndexedDB records are deleted only after the new project has been persisted successfully.
- On merge, an existing file's backend wins. Manifest backend metadata is applied only to paths that do not already exist.
- Merge attempts restore the in-memory project, prior IndexedDB bytes, and remove newly created metadata/payloads if a write fails.
- Path safety, duplicate-path rejection, manifest version, backend names, and manifest references are validated before project mutation.

## Implementation

- Added manifest creation/parsing to `fleditor-project-archive.js`.
- Added `readArchiveBytes()` to the storage-aware project facade.
- Updated ZIP import/export to preserve and honor manifest metadata.
- Updated cache-busting versions and added focused archive, storage-model, and integration smoke coverage.

## Validation

Run the focused FLEditor archive, storage model, migration, project, and integration smoke tests. Full FlatL suites are intentionally not run as part of this stage.
