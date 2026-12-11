# Stage 823 — DBSL IndexedDB storage and FLEditor project-file integration

## Status

Stage835 implements explicit SQLite asset metadata and IndexedDB primitives;
Stage836 adds the WASM runtime-boundary load/save bridge; Stage837 adds
SQLite-aware Project Explorer operations and portable archive metadata; Stage838
adds the `fs.*` WASM filesystem overlay for explicitly tagged SQLite project
assets, including connection-aware remove and runtime-boundary metadata cleanup;
Stage839 routes `file.*` handles through the same private workspace with exclusive
DBSL/file-handle leases. Stage840 serializes Project Explorer mutations against runtime
startup/execution. Stage841 makes the SQLite workspace's IndexedDB metadata/payload
save and deletion set one transaction. Cross-layer atomicity with the separate project
index persistence, cross-tab coordination, and `:mem:name` persistence remain
unfinished; this document does not claim the full design is complete.

## Goals

- Support SQLite database files in FLEditor/WASM without storing their binary contents as Base64 inside the existing `project.files` / localStorage project representation.
- Keep the existing FLEditor project filesystem and its current Project Explorer interactions. Do not redesign or migrate the whole project filesystem to IndexedDB.
- Keep the FlatL-facing database API consistent across Native and WASM. The exact public namespace spelling (`dbsl` versus `db`) must follow the API decision already established for the implementation; examples in the discussion used `db.open(...)`.
- Support project database files and named in-memory databases as separate storage categories with separate lifecycle rules.

## Agreed storage model

Use a mixed backend model with explicit per-file storage metadata. Storage must never be inferred from the file extension.

- `project`: ordinary files managed by the existing FLEditor project filesystem.
- `indexeddb`: file payloads stored in IndexedDB and represented in the project by a lightweight stub/metadata entry.
- IndexedDB-backed file metadata includes a stable `storageId` independent of the file path and extension.
- Renaming a file or changing its extension preserves its backend and `storageId`.
- A `.db` extension alone does not make a file an IndexedDB database. For example, a file created by FlatL filesystem APIs with a `.db` suffix remains an ordinary `project` file unless it is explicitly created/imported as an IndexedDB-backed database file through the database/file integration.
- Copying an IndexedDB-backed file creates an independent copy with its own storage identity; it must not create two names that unintentionally mutate the same database payload.

## Project database files

- A project database such as `orders.db` is visible in Project Explorer under its normal project path/name.
- Its actual SQLite bytes live in IndexedDB; the project contains only the stub/metadata needed to resolve it.
- Project DB files are persistent as project assets. The DBSL `Persistent memory` setting does not control them.
- `db.open('orders.db')` (illustrative API spelling) opens the project database associated with that project path.
- The implementation must provide a private SQLite/WASM filesystem or equivalent adapter for active database access. IndexedDB is asynchronous while SQLite's conventional VFS I/O is synchronous; do not assume SQLite can directly use IndexedDB as a synchronous file. Stage836 loads explicitly tagged project DB assets into `/__flatl_sqlite__/` before a FLEditor run and persists workspace database files back to IndexedDB after the run. The `dbsl.open(path)` public API remains unchanged; relative paths are prefixed internally in the WASM DBSl runtime. This is a whole-file in-memory workspace and has memory implications for large databases.
- Do not place project DB payloads into the generic `project.files` Base64 representation or the generic MEMFS project snapshot path.

## File operations and filesystem integration

Keep the existing FLEditor project filesystem architecture. Add the smallest necessary storage-aware adapter/integration so operations resolve a file's backend from metadata rather than extension.

The behavior must be consistent whether initiated from Project Explorer or FlatL filesystem operations:

- Read/write/open resolve the actual backend and payload.
- Rename changes the project path/name while preserving storage kind and `storageId`.
- Extension changes do not migrate the file between backends.
- Copy creates independent content and metadata.
- Delete removes both the project entry/stub and its IndexedDB payload when applicable.
- Creating a normal file through FlatL filesystem APIs always creates a normal `project` file, even if its name ends in `.db`.
- Creating/opening a project database through DBSL creates/resolves an IndexedDB-backed project file.

### Recursive directory deletion

The existing `×` action on directories must continue to work and delete the directory recursively across both backends:

- all ordinary `project` files;
- all IndexedDB-backed files and their payloads;
- nested directories and their entries;
- all associated metadata and storage mappings.

Before deleting an IndexedDB-backed database, close any active SQLite connection associated with it. Avoid orphaned IndexedDB records. If a backend deletion fails, report the failure and do not falsely present the whole operation as successfully completed; design cleanup/recovery so partial deletion can be reconciled safely.

## Project Explorer UI

Preserve the current mobile and desktop Project Explorer interaction model shown in the user's reference screenshot:

- Keep the existing `×` delete affordance for ordinary filesystem files.
- Keep the existing `×` delete affordance for IndexedDB-backed files.
- Keep the existing `×` delete affordance for directories.
- Do not add a textual `IndexedDB` label or other text on the right of a filename.
- Show only a distinct database icon (or the established visual icon treatment) for IndexedDB-backed files. The icon is driven by storage metadata, not extension.
- Normal project files retain their existing icons and delete controls.

## Project import/export

Project ZIP import/export must preserve the project as a portable, self-contained artifact:

### Export

- Export ordinary project files using the existing mechanism.
- For every IndexedDB-backed project-file stub, resolve and include the actual SQLite binary payload at the corresponding project path/name in the ZIP.
- Never export internal IndexedDB `storageId` values as required portable identifiers.
- The exported ZIP must contain real `.db` file contents, not stubs.
- Avoid unnecessary Base64 conversion and full-project duplicate copies where practical; account for large DB sizes and current import/export limits.

### Import

- Detect database payloads in the archive and validate them as supported SQLite databases (the exact policy for invalid/non-SQLite `.db` files must be explicit; extension alone must not force database classification).
- Store imported IndexedDB-backed DB payloads in the destination browser's IndexedDB with newly allocated storage IDs.
- Recreate project stub/metadata entries preserving the original project path/name.
- Do not reuse storage IDs from the source archive; imported projects must not alias or overwrite databases belonging to another project.
- Preserve ordinary files, including ordinary files named with `.db`, as ordinary project files when their metadata/type says they are ordinary files.

### Individual Project Explorer operations

- Download of an IndexedDB-backed project file downloads the actual SQLite bytes, not its stub.
- Upload/import of a database file stores its bytes in IndexedDB and creates/updates the corresponding project entry.
- Rename, copy, and delete use the same backend-aware semantics described above.

## Named in-memory databases (`:mem:name`)

These are distinct from project database files:

- `:mem:name` always identifies a named in-memory SQLite database, never a project path.
- Each name identifies an independent logical database.
- The SQLite connection remains an in-memory database while active; IndexedDB is used only for persistence snapshots/restoration when enabled (for example via SQLite Online Backup API or an equivalent safe snapshot mechanism).
- `Persistent memory = OFF`: named memory DBs are volatile and are not restored after runtime shutdown.
- `Persistent memory = ON`: named memory DBs are saved to IndexedDB and restored on a later runtime launch.
- The same FlatL source code works with either setting.
- This setting applies only to `:mem:name`, never to project DB files.

## DBSL Settings UI

- The DBSL settings page lists only persistent named memory databases (`:mem:name`) that can be dropped through this settings UI.
- It must not list project database files such as `orders.db`; those are managed as project files in Project Explorer.
- Each listed named memory DB has a `Drop` action that removes its persistent IndexedDB snapshot/record.
- When `Persistent memory` is OFF, named memory databases are volatile; do not present them as persistent databases available for Drop.

## Important technical constraints / open design work

- IndexedDB operations are asynchronous; conventional SQLite VFS operations are synchronous. The initial adapter must explicitly manage load/save boundaries and avoid claiming direct synchronous IndexedDB access.
- Large database memory use remains a concern if a whole database is loaded into WASM memory while open. Evaluate chunking/snapshot strategy and a future OPFS-backed VFS separately; do not silently broaden Stage 823 into a full filesystem migration.
- Define how FlatL filesystem read/write operations interact with an open SQLite database and how SQLite connections are invalidated/closed on rename, delete, project close, and runtime shutdown.
- Define validation and classification rules for uploaded/imported `.db` files without using the extension as the sole source of truth.
- Preserve existing project import/export size limits unless a separately reviewed change is made; large DB support may require a deliberate limit/streaming design.

## Non-goals

- Do not migrate all FLEditor project files to IndexedDB.
- Do not redesign the existing project filesystem or Project Explorer.
- Do not use the `Persistent memory` setting to control project database files.
- Do not show project database files in the DBSL persistent-memory Drop list.
- Do not infer backend from `.db` (or any other) extension.
- Do not implement OPFS as part of this stage unless separately approved.

## Verification plan

Add targeted tests for at least:

- normal `project` file named `something.db` remains in project storage;
- IndexedDB-backed database renamed to a different extension retains its backend and data;
- normal file renamed to `.db` remains a normal project file;
- copy of an IndexedDB-backed DB is independent;
- individual download returns SQLite bytes and upload restores a usable DB;
- project ZIP export contains real DB bytes and import restores them under new storage IDs;
- recursive directory deletion removes mixed project/IndexedDB contents and nested descendants;
- active SQLite connections are closed or safely invalidated before deletion;
- `:mem:name` persistence ON/OFF behavior and Settings Drop list isolation from project DB files.

Run only the relevant targeted test cases during implementation; do not run the full test suite by default.


## Stage836 implementation boundary

- Added `flat_dbsl_set_path_prefix()` as a WASM host hook. In Emscripten builds,
  relative DBSl paths are resolved beneath the configured private workspace;
  `:memory:`/colon-prefixed names and absolute paths retain their existing path
  handling. Relative paths containing `..` traversal segments are rejected while the
  prefix is active; harmless `.` segments retain normal path semantics. Native DBSl open behavior is unchanged.
- Added `fleditor-dbsl-storage.js` to load explicit SQLite assets before execution
  and write database files back to IndexedDB after runtime completion. SQLite
  journal/WAL/SHM sidecars are not treated as independent project DB assets.
- SQLite assets are no longer hydrated as Base64 editor-cache payloads or copied
  into the generic project MEMFS snapshot. Project metadata retains lightweight
  file stubs.
- This bridge does not yet provide direct FlatL filesystem API interoperability,
  active-connection-aware rename/delete, Project Explorer DB editing, or a
  synchronous IndexedDB VFS. Large DBs are loaded whole into WASM memory.


## Stage837 implementation boundary

- Project-storage facade now exposes explicit SQLite asset creation and treats
  database payloads as empty binary tree stubs. Generic editor writes reject
  SQLite assets; archive reads and downloads use the actual IndexedDB bytes.
- Rename preserves `kind: "sqlite"` and `storageId`; copy duplicates the bytes
  into a new storage identity; delete and recursive directory deletion use a
  single IndexedDB readwrite transaction for all metadata and payload removals.
- Project ZIP manifest version 2 records `{storage: "indexeddb", kind: "sqlite"}`
  for SQLite entries. Version 1 manifests remain supported. Import validates the
  SQLite header only when the explicit kind marker is present; an empty payload
  is also allowed for a newly-created placeholder database. `.db`/`.sqlite`
  extensions do not classify ordinary files.
- Project Explorer includes an explicit **Import SQLite** action and database
  icon, and individual downloads read the real database payload.
- The VM closes DBSL connections when the VM terminates. Project Explorer
  mutations, database downloads and project ZIP export are blocked while a run
  is active, so operations occur after the runtime has committed and released
  its private workspace. This stage does not add a connection manager for
  databases opened outside that VM lifecycle.
- Direct FlatL filesystem calls (`fs.read/write/rename/delete`) are not yet
  transparently routed to SQLite IndexedDB assets. Open database paths are not
  available as ordinary editor files. `:mem:name` persistence remains separate.


## Stage838 implementation boundary

- `flat_dbsl_runtime` maintains a bounded per-run registry of explicitly tagged
  project database paths. Existing IndexedDB assets are registered before the
  program starts; a successful relative `dbsl.open(path)` registers a newly
  created project database path immediately.
- In the WASM build with DBSL enabled, `fs.exists`, `fs.isFile`, `fs.listDir`,
  `fs.mkdir` collision checks, and `fs.remove` resolve or enumerate these paths
  against `/__flatl_sqlite__/`. The normal `/fleditor` MEMFS tree remains free of
  SQLite payloads. Directories containing registered database assets are
  represented in `/fleditor` and remain non-empty to `fs.remove`.
- `fs.remove` refuses an open database with `fs.remove.busy`. Once the file is
  removed from the private workspace, the runtime-boundary persistence pass
  removes its IndexedDB metadata/payload and project stub. The path registry is
  cleared after persistence.
- The FLEditor startup order now hydrates ordinary MEMFS first and prepares the
  SQLite workspace second, so workspace parent directories cannot be erased by
  the generic MEMFS synchronization.
- The separate `file.*` handle API is not routed to SQLite paths in this stage.
  Direct file reads/writes, file-handle/DBSL mutual exclusion, and Project
  Explorer mutations while active remain separate integration work.


## Stage839 implementation boundary

- `file.*` open operations resolve explicitly registered SQLite project paths to
the private `/__flatl_sqlite__/` workspace. They never open the zero-byte
project-tree stub.
- An exclusive path lease prevents a DBSL connection and a `file.*` handle from
being open on the same SQLite project asset at the same time. It also prevents
multiple `file.*` handles from concurrently opening the same asset.
- `dbsl.open()` reports `dbsl.path.busy` while a file handle owns the path;
`file.<open-function>.busy` is reported when DBSL or another file handle owns it.
`fs.remove()` rejects both kinds of lease with `fs.remove.busy`.
- Closing a file handle releases its lease. VM teardown clears any remaining
leases before the file table is destroyed, including abnormal termination.
- Raw file writes operate on the workspace copy and are committed through the
existing runtime-boundary persistence path. The IndexedDB adapter validates the
SQLite header; invalid bytes are rejected and the previously persisted payload
is not replaced.
- Ordinary files are unaffected, and file extensions never determine SQLite
classification. Native behavior remains unchanged.
- Project Explorer rename/delete coordination with an active run, a synchronous
IndexedDB VFS, and `:mem:name` persistence remain out of scope.


## Stage842 implementation boundary

- SQLite workspace commits now include a durable journal entry in the same IndexedDB transaction as metadata and payload updates. The journal remains pending until the separate FLEditor project-model save succeeds.
- Startup recovery reconciles journaled paths against authoritative SQLite metadata, recreates missing project-tree stubs, removes stale deleted-database stubs, preserves newer path owners, persists the repaired project model, and then acknowledges the journal. Failed project saves or recovery attempts leave the journal available for retry.
- IndexedDB schema version 1 upgrades in place to version 2 without replacing existing metadata or payload records. The project model and IndexedDB are still separate persistence systems; no cross-store atomicity, OPFS, or cross-tab locking is claimed.


## Stage845 implementation boundary — named-memory path isolation

- WASM `dbsl.open(':mem:name:')` recognizes and validates the explicit named-memory syntax before project path resolution.
- The name is converted to a SQLite `file:` URI with `mode=memory&cache=shared`, so same-name opens in one runtime share an in-memory database and never create a MEMFS/project file.
- Allowed name characters are ASCII letters, digits, `.`, `_`, and `-`; malformed names fail with `dbsl.memory-name.invalid`.
- Native path behavior and ordinary relative project SQLite paths remain unchanged.
- This is the first half of the named-memory design. Snapshot serialization/restoration, the Persistent memory preference, and Settings → DBSL list/Drop UI are deliberately not claimed as implemented in Stage845 and remain the next implementation work.
