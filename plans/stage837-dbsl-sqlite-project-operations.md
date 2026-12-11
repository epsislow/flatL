# Stage837 — DBSL SQLite-aware project operations and portable archives

## Goal

Complete the next layer after Stage836: make explicit SQLite project assets
behave correctly in FLEditor Project Explorer and project import/export without
copying their payloads into `project.files` or inferring type from extensions.

## Implementation

- Added `FleditorProjectStorage.createSqliteDatabaseFile()` to create an
  explicitly classified SQLite asset, a zero-byte binary tree stub, metadata,
  IndexedDB path indexes, and parent directories.
- Generic `readFile()` returns only the empty binary stub for SQLite assets;
  generic `writeFile()` rejects them. `readArchiveBytes()` continues to return
  the actual IndexedDB database bytes.
- Rename keeps `kind: "sqlite"` and `storageId`; copy clones the database into a
  new storage identity; delete updates project indexes and removes metadata and
  payload. Recursive mixed-backend deletion now batches all metadata/payload
  removals into one IndexedDB readwrite transaction.
- ZIP storage manifest version 2 supports explicit per-file kind metadata while
  preserving the version-1 string backend format. Version-1 manifests and ZIPs
  without a manifest remain readable.
- SQLite archive entries are validated against the SQLite file signature only
  when the manifest explicitly marks `kind: "sqlite"`; zero-byte placeholders
  are accepted for newly-created databases. An ordinary `.db` or `.sqlite` file
  remains an ordinary project file.
- ZIP export includes actual database bytes and explicit kind metadata. ZIP
  import creates new IndexedDB storage identities and lightweight project stubs;
  merge rejects attempts to overwrite SQLite assets with ordinary files or the
  reverse.
- Project Explorer has an explicit **Import SQLite** action that validates the
  database header and can replace an existing SQLite asset without overwriting
  ordinary files, a database icon, a per-file download action that downloads
  actual IndexedDB bytes, and prevents opening SQLite stubs as editable files.

## Boundaries

- SQLite payloads remain in IndexedDB and are never duplicated into generic
  project Base64/localStorage or MEMFS snapshots.
- The VM closes DBSL connections on VM termination. Project Explorer rename,
  copy, delete, SQLite import, download, ZIP export and project-empty operations
  are blocked while a run is active, so they cannot race the private workspace
  or bypass the runtime's final SQLite commit. No independent long-lived
  connection manager is added in this stage.
- Direct FlatL filesystem operations are not yet transparently routed to
  SQLite assets. `:mem:name` persistence and settings remain separate work.
- ZIP import/export retains existing 50 MB per-file and 100 MB total limits.

## Verification

- `storage_registry_smoke.mjs`: transactional mixed-backend batch deletion.
- `storage_aware_project_model.mjs`: SQLite stub, real-byte archive read,
  generic write rejection, rename identity preservation, independent copy,
  and recursive deletion index cleanup.
- `project_archive_smoke.mjs`: manifest v2 SQLite metadata/header validation,
  v1 compatibility, legacy ZIP behavior, path and CRC validation.
- `storage_explorer_integration_smoke.mjs`: Project Explorer import/download,
  database indicator, and ZIP import/export integration hooks.
