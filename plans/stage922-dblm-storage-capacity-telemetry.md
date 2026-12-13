# Stage922 — DBLM LMDB storage and map-capacity telemetry

## Goal

Make the online rebuild journal's logical byte count distinguishable from LMDB's environment capacity and on-disk data-file extent. Establish the observable facts needed before designing any `MDB_MAP_FULL` recovery or automatic map growth.

## API

Add `dblm.storageStats(db) -> OBJECT` with an environment-wide point-in-time snapshot:

- `mapSize`: LMDB environment map capacity in bytes (`MDB_envinfo.me_mapsize`).
- `dataFileBytes`: current logical length of the environment's `data.mdb` file, from the platform filesystem stat call.
- `usedBytes`: page-extent estimate `(lastPage + 1) * pageSize`, using LMDB's `me_last_pgno` and page size.
- `freeMapBytes`: `max(mapSize - usedBytes, 0)`; this is remaining map extent, not a reservation or guarantee that a transaction will fit.
- `pageSize`, `lastPage`, `lastTxnId`, `maxReaders`, `numReaders`.
- `mainBranchPages`, `mainLeafPages`, `mainOverflowPages`, `mainEntries`: page and entry statistics for DBLM's primary DBI only, as reported by `mdb_env_stat`. The primary DBI also contains DBLM internal named-DBI descriptors, so `mainEntries` is not the public record count.

The API reads LMDB environment information and filesystem metadata without opening a new DBLM transaction. Values are diagnostic snapshots and may change immediately under concurrent writers/readers.

## Interpretation and boundaries

- `indexRebuildStatus().journalBytes` remains the exact logical encoded delta-journal footprint, not LMDB page allocation or filesystem usage.
- `dataFileBytes` is the data file's logical length; it is not filesystem-allocated blocks, free disk space, or live user payload bytes.
- `usedBytes` is the LMDB page-extent estimate, not live page occupancy; free-list pages can make it differ from live data.
- `main*` counters cover the primary DBI only and do not aggregate all named index, catalog, and rebuild DBIs.
- `freeMapBytes` is not a prediction of transaction success. LMDB page allocation, transaction shape, readers, and internal structures affect whether a write fits.

## MDB_MAP_FULL and growth decision

DBLM does not transparently retry a failed write or explicit transaction. A safe growth mechanism cannot simply call `mdb_env_set_mapsize` after one failure: DBLM environments are process-wide and shared by handles; active transactions and cursors can retain mappings/snapshots; resizing must be coordinated with the shared environment registry and all users. Stage922 therefore adds diagnostics only. It does not remap, retry, or alter existing failure semantics. A later stage must define environment-wide quiescence, reader coordination, explicit-transaction behavior, retryability of implicit operations, and cross-process map-size coordination before implementing growth.

## Tests

- Test #116 verifies map capacity, page size, data-file length, extent/free-map fields, reader metadata, and primary-DB statistics before and after writes.

## Validation

Record actual build/test results in `plans/04_IMPLEMENTATION_STATUS.md` when the stage is packaged.
