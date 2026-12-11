# Stage841 — SQLite Workspace Atomic Persistence

## Goal

Make the runtime-boundary save of explicitly tagged SQLite project assets atomic across the IndexedDB metadata and payload stores. A failed validation, metadata collision, missing existing payload, or IndexedDB transaction failure must not leave only part of the workspace snapshot applied.

## Implementation

- Added `IndexedDbFileStorage.commitSqliteDatabaseFiles(projectId, writes, deletes)`.
- Validates all paths, duplicate/conflicting operations and SQLite headers before mutation.
- Opens one IndexedDB readwrite transaction spanning metadata and payload stores.
- Existing SQLite records retain their `storageId`; newly discovered workspace DB files receive new independent IDs.
- Existing write targets must already be explicitly tagged `storage: "indexeddb", kind: "sqlite"` and have a valid payload record.
- Delete targets must be SQLite metadata; generic IndexedDB and project-backed files cannot be removed through this API.
- `FleditorDbslStorage.persist()` now stages all workspace file bytes and absent prior database paths, then commits the entire set through this one API. Project stubs and path indexes are changed only after the IndexedDB transaction succeeds.
- Updated FLEditor cache versions for the storage adapter and DBSL bridge.

## Verification

- Storage registry test covers failed preflight preserving the old payload and scheduled deletions, successful multi-file write/create/delete, and stable identity on update.
- DBSL bridge test simulates an IndexedDB commit failure and verifies no project stubs, metadata, payload records, or project-index persistence are changed.
- Run all FLEditor Node smoke tests plus native `file`, `fs`, and `dbsl` targeted suites.

## Boundaries

- Atomicity covers SQLite metadata and payload changes inside IndexedDB. The separate project model persistence layer is updated after that transaction and is not part of the same browser transaction.
- This does not add cross-tab runtime locking, OPFS, a synchronous IndexedDB VFS, or active runtime Explorer mutations.
- Native DBSL and `dbsl.open(path)` remain unchanged.
