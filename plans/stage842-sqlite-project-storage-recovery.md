# Stage842 — SQLite Project Storage Recovery and Consistency

## Goal

Close the cross-store consistency gap left by Stage841. SQLite database bytes and
metadata are committed in IndexedDB, while the lightweight FLEditor project
model is saved separately. If the IndexedDB transaction succeeds but the
project-model save fails, the database payload must remain recoverable and the
project index must be reconciled on the next editor startup.

## Implementation

- Upgrade the FLEditor IndexedDB schema from version 1 to version 2 and add the
  `sqliteProjectCommits` journal store, indexed by `projectId`.
- `commitSqliteDatabaseFiles()` now writes its recovery journal entry in the
  same readwrite transaction as SQLite metadata and payload changes. The
  journal records a unique commit ID and the saved/removed paths.
- Add `listPendingSqliteDatabaseCommits()` and
  `acknowledgeSqliteDatabaseCommits()` to enumerate and retire journal entries.
- `FleditorDbslStorage.persist()` acknowledges a journal entry only after
  `FleditorProjectStorage.persistProject()` succeeds. If the project save
  fails, the journal remains durable in IndexedDB.
- Add idempotent `FleditorDbslStorage.recoverProject()`. It reconciles affected
  paths against current authoritative SQLite metadata, recreates missing
  lightweight project stubs, removes stale stubs for deleted databases,
  preserves paths that have since been claimed by newer generic/project file
  metadata, persists the reconciled project model, and only then acknowledges
  pending journal entries.
- Run recovery during FLEditor startup after IndexedDB file hydration and
  before the normal project-model save.
- Delete pending journal entries when a whole project is deleted.
- Bump the relevant browser cache versions.

## Consistency properties

- SQLite payload, metadata and its recovery journal are committed atomically in
  one IndexedDB transaction.
- The journal is retained across project-model persistence failures and failed
  recovery attempts.
- Recovery uses current metadata as authority, not the stale path list in the
  saved project model.
- Repeated recovery is idempotent; a journal entry is removed only after the
  reconciled project model has been saved successfully.
- Existing version-1 IndexedDB databases are upgraded in place; metadata and
  payload identities remain intact.

## Boundaries

- IndexedDB and the browser project-model store remain separate persistence
  systems; this stage does not claim a cross-store atomic transaction.
- Recovery is journal-based and runs at FLEditor startup. It does not add
  cross-tab locking or change the runtime-boundary private WASM workspace.
- No OPFS, synchronous IndexedDB VFS, project-model migration, or change to
  native `dbsl.open(path)` is introduced.

## Verification

- Storage registry smoke: atomic journal creation/acknowledgement and an
  in-place version-1 to version-2 schema upgrade preserving existing payloads.
- DBSL runtime storage smoke: simulated IndexedDB commit failure, simulated
  project-model save failure, failed recovery retry, successful idempotent
  reconciliation of a created and deleted SQLite path.
- FLEditor storage integration and Remote Tunnel networking smoke tests.
- Additional native file/fs/dbsl suites and non-WASM FLEditor smoke targets.
- Full `make test-mjs` WASM portion requires Emscripten (`emcc`), which is not
  available in the current build environment.
