# Stage 824 — FLEditor per-file storage registry and IndexedDB adapter

## Status

Implemented as a standalone storage foundation. The Project Explorer, project model,
FlatL filesystem bridge, and project ZIP import/export flows are intentionally not
integrated in this stage.

## Scope delivered

- Added `docs/fleditor_site/js/fleditor-storage.js`.
- Added an explicit per-file storage metadata registry:
  - `storage: "project"` for files owned by the existing project filesystem.
  - `storage: "indexeddb"` plus a stable `storageId` for IndexedDB-backed files.
- Added an IndexedDB adapter with separate metadata and binary-payload object stores.
- Metadata and payload keys are scoped by `projectId`; a same-path file in another
  project cannot resolve or overwrite this project's record.
- Added create, metadata lookup/list, read, write, rename, copy, delete, and
  project-cleanup operations.
- Added the script to the FLEditor page before the existing project module so the
  storage API is available as `FleditorStorage`.

## API

```js
const storage = new FleditorStorage.IndexedDbFileStorage();
await storage.open();

await storage.registerProjectFile(projectId, "src/main.fl");
const meta = await storage.createIndexedDbFile(
  projectId,
  "data/orders.db",
  new Uint8Array(sqliteBytes)
);

const bytes = await storage.readFile(projectId, "data/orders.db");
await storage.writeFile(projectId, "data/orders.db", updatedBytes);
await storage.renameFile(projectId, "data/orders.db", "data/orders.bin");
await storage.copyFile(projectId, "data/orders.bin", "backup/copy.any");
await storage.deleteFile(projectId, "backup/copy.any");
storage.close();
```

`projectId` is deliberately explicit at this layer. The current project model does not
yet expose a stable project identifier; selecting and persisting that identity belongs
to the next integration stage. The adapter does not guess it from a project name or
file path.

## Storage semantics

- File extension is never consulted to choose a backend.
- Renaming changes only the path metadata; the IndexedDB `storageId` and payload stay
  the same.
- Copying an IndexedDB-backed file allocates a new `storageId` and copies its bytes.
- Project-backed files are registered as `storage: "project"` and cannot be read or
  written through the IndexedDB payload adapter. For a project-backed `copyFile`, this
  registry creates destination metadata only; the caller must copy the bytes through
  the existing project filesystem.
- Deleting an IndexedDB-backed file removes its metadata and payload in one
  read-write transaction.
- Project cleanup removes only records belonging to the supplied project ID.
- Duplicate destination metadata is rejected rather than silently overwritten.
- IndexedDB open/upgrade and all payload operations remain asynchronous.

## IndexedDB schema

Database: `flatl-fleditor-storage`, version 1.

- `fileMetadata`, key path `id`, index `byProject`.
- `filePayloads`, key path `id`, indexes `byProject` and unique compound
  `byStorageId` (`[projectId, storageId]`).

The metadata record stores `projectId`, normalized `path`, `storage`, and, for the
IndexedDB backend, `storageId`. The payload record stores the binary `Uint8Array`
separately from project metadata.

## Tests

Added `test/fleditor/storage_registry_smoke.mjs`. It exercises the adapter against a
small IndexedDB test double and verifies:

- create and read metadata/payload;
- binary write and read-back;
- rename preserves storage identity and bytes;
- copy gets an independent identity and payload;
- explicit project-backend metadata and rejection of IndexedDB payload access;
- same path in two projects remains isolated;
- file deletion removes metadata;
- project cleanup removes only that project's metadata and payloads;
- path normalization and invalid metadata rejection.

Run:

```sh
node test/fleditor/storage_registry_smoke.mjs
```

Result: PASS.

## Deliberately deferred

- Stable project ID generation/persistence and migration of existing projects.
- Reading/writing IndexedDB-backed entries through `project.files` or MEMFS.
- Project Explorer database icon and storage-aware rename/copy/delete UI.
- DBSL open/close integration and the private SQLite/WASM filesystem.
- ZIP import/export materialization of actual SQLite bytes.
- Upload/download behavior and recursive mixed-backend directory deletion.
- Named `:mem:name` persistence and its Settings UI.

These remain outside the Stage 824 foundation and will be implemented in later complete
stages. No existing project files are migrated or reclassified by this stage.
