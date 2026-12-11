# Stage829 — FLEditor storage consistency audit

## Goal

Provide a read-only diagnostic of the relationship between the project file cache, the per-file metadata registry, IndexedDB payload records, and the persisted `indexedDbPaths` classification.

## Checks

- IndexedDB metadata that references a missing payload.
- IndexedDB payload records that have no matching metadata.
- Project files that have no metadata record.
- Project-backed metadata whose project file is missing.
- IndexedDB metadata whose file is absent from the editor cache.
- `indexedDbPaths` entries that disagree with the authoritative metadata backend.
- Invalid metadata and malformed payload records.

## Behavior

- The audit is read-only. It does not create metadata, rewrite payloads, remove records, or attempt to infer a backend from a filename.
- A missing IndexedDB payload is reported as an error; it is never reconstructed from the editor cache automatically.
- The Project settings dialog exposes a Storage diagnostics action with a concise report and bounded issue details.
- The storage adapter performs metadata and payload inspection in a single readonly IndexedDB transaction.

## Validation

Focused tests cover a clean project and deliberately corrupted cases: missing payload, orphan payload, project file without metadata, project metadata without a project file, and stale `indexedDbPaths`. Existing storage migration, ZIP, project, and binary smoke tests are also run. Full FlatL suites are intentionally not run.
