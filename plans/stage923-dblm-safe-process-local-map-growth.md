# Stage923 — DBLM safe process-local LMDB map growth

## Goal

Provide a safe, explicit recovery primitive after `MDB_MAP_FULL` without silently replaying arbitrary application operations. The primitive must remap the process-wide LMDB environment only when every transaction in this process has ended, while allowing multiple DBLM handles that share the same `MDB_env`.

## Public API

`dblm.mapGrow(db, newMapSize) -> BOOL`

- `newMapSize` is a positive, exactly representable integer supported by the target.
- Equal to the current map size is a successful no-op.
- Smaller than the current map size fails with `dblm.mapGrow.not_larger`; map shrinking is not supported.
- Any active transaction fails with `dblm.mapGrow.busy`.
- A valid larger size calls `mdb_env_set_mapsize()` and refreshes the registry's active map-size cache.
- The operation applies to the single process-wide `MDB_env`, so all DBLM handles for that canonical path observe the new map. Multiple handles do not by themselves block growth.

## Transaction/remap coordination

- Wrap all runtime `mdb_txn_begin`, `mdb_txn_commit`, and `mdb_txn_abort` calls for published environments.
- Before beginning a transaction, acquire the DBLM registry mutex, locate the environment, increment its active transaction count and an environment reference, then release the mutex and call LMDB. On begin failure, undo both counters.
- Before finishing a transaction, capture its environment, call LMDB commit/abort, then decrement the active transaction count, broadcast the registry condition, and release the tracking reference. LMDB frees a transaction on commit even when commit returns an error, so the wrapper captures the environment first.
- `mapGrow` holds the same registry mutex across the zero-active check and `mdb_env_set_mapsize()`. New transaction begins cannot slip between the check and remap; transaction finish cannot be active at the point the check succeeds.
- Tracking references ensure a concurrent close cannot destroy the environment while an implicit transaction is being created or used.
- Transactions used only during initial environment construction occur while the registry slot is reserved but unpublished; they remain outside this runtime counter because no caller can invoke `mapGrow` on that environment yet.

## Recovery semantics and boundaries

- DBLM does not automatically retry `MDB_MAP_FULL` and does not replay user operations. Applications may grow the map after an implicit write returns; an explicit transaction must be aborted before growth and the application must decide whether to retry its work.
- `mdb_env_set_mapsize()` changes the mapping immediately for the current process. LMDB persists the larger map size to environment metadata only after a successful write transaction commit.
- Other processes using the same environment are not remapped by this API. Once a successful write persists the larger size, another process can receive `MDB_MAP_RESIZED` when the database grows beyond its local mapping. It must adopt the new size through LMDB's zero-size `mdb_env_set_mapsize()` procedure. DBLM does not yet expose automatic cross-process refresh/retry.
- The API does not shrink maps, handle filesystem exhaustion, or guarantee that a given transaction will fit merely because free map extent is large enough.

## Tests

- #117: shared handles observe growth; subsequent implicit operations release their transaction guards; a successful write persists the new map size across close/reopen; equal-size growth is idempotent.
- #118: an explicit read transaction blocks remapping.
- #119: map shrink is rejected.
- #120: an implicit cursor snapshot blocks remapping.

## Validation

Record the actual build, syntax, focused regression, example, docs, and archive checks in `plans/04_IMPLEMENTATION_STATUS.md` before packaging. Do not claim automatic retry or cross-process refresh support.
