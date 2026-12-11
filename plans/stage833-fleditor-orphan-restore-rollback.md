# Stage833 — FLEditor orphan restore rollback integrity

## Goal

Make orphan restoration atomic across the IndexedDB association and the in-memory project model. If reading the restored bytes or persisting the project fails, the project must return to the exact state it had before the restore attempt.

## Changes

- Snapshot whether the destination file existed and its previous value.
- Snapshot the `indexedDbPaths` array and `dirs` array, preserving an originally absent property as absent.
- Snapshot the editor payload-cache entry for the destination path.
- On failure, restore all snapshots rather than merely deleting the destination and filtering one index entry.
- Detach only the metadata association created by this restore, retaining the orphan payload and its previous recovery path.
- If detaching the association also fails, surface an explicit combined rollback error while preserving the original failure as its cause and exposing the rollback error.

## Validation

- Extend the storage-aware project model smoke test with pre-existing IndexedDB path and directory entries.
- Simulate localStorage persistence failure during restore and verify the project file map, path index and directory list are unchanged and the payload remains orphaned.
- Verify a subsequent successful restore still retains the original storageId and keeps IndexedDB bytes out of localStorage project JSON.
- Run syntax checks and the storage registry, storage-aware project model, Explorer integration, project ZIP, migration, project and HEX smoke tests.
