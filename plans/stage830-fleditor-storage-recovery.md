# Stage830 — FLEditor Storage Recovery

## Goal

Add a controlled recovery workflow on top of the Stage829 read-only storage audit. Recovery is preview-first, requires explicit confirmation, revalidates the preview immediately before applying it, and avoids destructive cleanup.

## Recovery operations

1. **Register project metadata** for paths that exist in `project.files` but have no metadata, provided the path is not still marked in `indexedDbPaths`. The backend is explicitly `project`; file extensions are never used to infer storage.
2. **Hydrate the editor cache** for IndexedDB metadata entries whose payload exists but whose path is absent from the current project cache.
3. **Synchronize `indexedDbPaths`** from the IndexedDB metadata records, which are the authoritative backend registry.

The IndexedDB metadata-registration batch is applied in one read-write transaction. A conflicting record makes the transaction fail rather than overwrite existing metadata. The facade rebuilds the preview immediately before applying and rejects stale action paths. If a later cache hydration or project persistence step fails, the facade restores the in-memory cache/index snapshot and rolls back only the project metadata records created by that recovery batch.

## Explicitly not repaired

- Missing IndexedDB payloads are never reconstructed from the editor cache.
- Orphan payloads are not deleted; they may contain recoverable user data.
- Metadata records without corresponding project files are not deleted.
- Invalid metadata and invalid payload records are not rewritten or deleted.
- A path with no metadata that is still marked as IndexedDB is not silently converted to project storage.

These cases remain visible in the preview as requiring manual review.

## Persistence boundary

The recovery path persists only files whose metadata explicitly says `storage: "project"`. IndexedDB-backed values remain editor cache entries and are excluded from the localStorage project payload. This preserves the Stage827/Stage828 storage separation.

## UI

Project settings now provide **Preview safe recovery**. It displays the proposed operations and blocked/manual-review categories without mutation. The user must confirm before applying. Afterward, the UI runs the audit again and reports remaining issues.

## Tests

- Transactional metadata registration, stale-plan rejection, and metadata rollback in `storage_registry_smoke.mjs`.
- Recovery preview/apply, cache hydration, index synchronization, localStorage payload separation, and rollback after simulated persistence failure in `storage_aware_project_model.mjs`.
- Recovery UI wiring and non-destructive confirmation in `storage_explorer_integration_smoke.mjs`.
- Existing project ZIP, migration, project, and Hex smoke tests remain green.
