# Stage831 — FLEditor orphan payload identity and recovery

## Goal

Make IndexedDB payloads self-identifying enough to recover after a metadata association is lost, and expose conservative orphan management directly in the Project Explorer.

## Data model

- IndexedDB payload records now carry `path` alongside `projectId`, `storageId`, and `bytes`.
- `path` is the last known project-relative path; the filename is derived from its final component and is not stored separately.
- The metadata registry remains authoritative for the current file path.
- On project hydration/persistence and orphan listing, `syncPayloadPaths()` backfills or reconciles paths for valid metadata-to-payload associations. Ambiguous duplicate storageId references are not rewritten.
- Rename updates metadata and payload path in one IndexedDB readwrite transaction. Create/copy records the destination path; content writes preserve the existing path.
- Existing payloads without a path are backfilled while their metadata association still exists. If metadata was already lost before this version runs, the original path cannot be reconstructed and the user must choose one.

## Orphan inspection

- Project-scoped orphan listing excludes payloads referenced by metadata.
- Records with malformed bytes, mismatched keys, or duplicate storage IDs are shown as non-restorable rather than silently discarded. A valid legacy payload without a stored path remains restorable, but the user must enter the destination manually.
- Inspection reports byte size, SHA-256 when Web Crypto is available (bounded to payloads up to 64 MiB), a small known-signature classification, a bounded 128-byte hex preview, and a UTF-8 sample only when it appears printable.
- Signature detection is informational; it does not validate file integrity or infer an extension.
- Export downloads the original bytes unchanged and lets the user choose a filename.

## Restore and delete

- Restore requires an explicit destination path and explicit confirmation; if an older orphan has no saved path, the destination field starts blank.
- Restore revalidates the payload and metadata association inside one IndexedDB transaction, refuses existing file/directory and metadata/path conflicts (including parent/child collisions), creates IndexedDB metadata, updates the payload path, and retains the original storageId and bytes.
- The editor cache is hydrated from the restored payload; IndexedDB bytes remain out of the localStorage project JSON.
- If project persistence fails, the newly created metadata association is detached and the payload remains orphaned with its previous path.
- Permanent deletion is a separate explicit action with a destructive confirmation. The storage adapter rechecks that no metadata references the payload before deleting it.
- No orphan is restored or deleted automatically.

## UI

- A conditional **Storage Recovery** section appears beneath the normal file tree only when orphan payloads exist.
- Each item offers Inspect and Export; Restore appears only for structurally restorable payloads; Delete always requires a separate destructive confirmation.
- The section is not part of Settings and orphan records are never presented as normal project files before restoration.

## Validation

- Registry smoke coverage: payload path on create/copy/rename, legacy path backfill, SHA-256/signature/hex inspection, restore conflict, restore retaining storageId and bytes, and explicit orphan deletion.
- Project model coverage: explicit path restore, collision rejection, editor-cache hydration, and no IndexedDB payload duplication in localStorage.
- Explorer integration coverage: conditional recovery section and inspect/export/restore/delete wiring.
- Existing project ZIP, migration, project, and HEX smoke tests remain part of the regression run.
