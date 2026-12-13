# Stage924 — DBLM coordinated map growth policies

## Scope

Extend the existing Stage923 `dblm.mapGrow()` API with explicit transaction-activity policies. This archive implements `noActivity` and `wait`; `force` is intentionally specified but deferred to a later consecutive archive because safe transaction invalidation requires separate ownership/lifetime work.

## Public API

`dblm.mapGrow(db, newMapSize, mode?, timeoutMs?) -> BOOL`

- `newMapSize` remains a positive, exactly representable integer supported by the platform.
- `mode` defaults to `0` and accepts `0`, `1`, or `2`.
- `0 = noActivity`: never waits. If any process-local LMDB transaction is active, fail immediately with `dblm.mapGrow.busy`. Otherwise remap.
- `1 = force`: reserved for the next implementation slice. In this archive it fails with `dblm.mapGrow.force_not_implemented`; it must not abort transactions until safe invalidation semantics are implemented.
- `2 = wait`: allow currently active transactions to finish normally. Do not block new transaction begins while waiting. When the active count reaches zero, keep the registry mutex held across the zero-count check and `mdb_env_set_mapsize()` so no begin can race into the remap window.
- `timeoutMs` is valid only with `wait`. Zero means wait indefinitely. A positive value is a bounded wait; expiration returns `dblm.mapGrow.timeout` without changing the map.
- If the calling task itself owns an active explicit transaction or cursor on the same environment, `wait` fails immediately with `dblm.mapGrow.self_busy` to avoid waiting on its own resource.
- On single-threaded Emscripten builds, `wait` with other active transactions cannot block the only execution thread and returns `dblm.mapGrow.wait.unsupported`. An idle environment can still be resized with mode `wait`.
- Equal-size requests remain successful no-ops; shrinking remains rejected with `dblm.mapGrow.not_larger`.

## Synchronization design

- Reuse the Stage923 process-wide `active_txns` counter, begin/finish wrappers, registry mutex and condition variable.
- `noActivity` checks the active count under the registry mutex and fails immediately when nonzero.
- `wait` waits on the registry condition while the count is nonzero. The condition wait releases the registry mutex, so other transactions may begin and finish normally. The loop rechecks the count after every wakeup.
- Once the count is zero, the resize call is performed while still holding the registry mutex. This closes the race between the final zero check and a new transaction begin.
- Timeout uses a bounded condition wait. A timeout or wait primitive error leaves the current map unchanged and releases the registry mutex.
- The caller's own explicit transaction/cursor is detected from the current `FlatDblmRuntime` ownership tables before waiting.

## Deferred force semantics

`mode = 1` is reserved for a later archive. The intended behavior is to invalidate active transactions, and every later action on an invalidated transaction must use the same panic reason `dblm.resize.force.started`. It must not call `mdb_txn_abort()` arbitrarily from a foreign thread. The implementation must first establish safe ownership/abort coordination, cursor invalidation, handle invalidation, commit rejection, and lifetime guarantees. If safe invalidation cannot be guaranteed, force must fail safely rather than risk use-after-free or concurrent LMDB transaction access.

## Cross-process boundary

The policies in this API coordinate transactions tracked by the current process-wide DBLM registry only. They do not pause, abort, or wait for transactions in another process. Cross-process `MDB_MAP_RESIZED` adoption remains a separate follow-up and must use LMDB's zero-size `mdb_env_set_mapsize()` procedure only when local transaction constraints are satisfied.

## Tests

- #121: explicit `noActivity` mode rejects an active transaction immediately.
- #122: `wait` mode succeeds immediately when idle.
- #123: `wait` detects a transaction owned by its calling task and avoids self-deadlock.
- #124: a native concurrency harness holds a read transaction in a second runtime, verifies timeout leaves the map unchanged, then verifies `wait` completes after the other runtime commits.
- Retain Stage923 tests #117–120 as regression coverage.

## Follow-up estimates (not reserved archive numbers)

- Next likely archive: implement safe `force` invalidation and `dblm.resize.force.started`.
- Later archive: cross-process `MDB_MAP_RESIZED` adoption.
- Later archive: extend `storageStats()` with explicit map occupancy percentage and remaining-capacity indicators.
- Later archive: integrated stress/regression matrix and Native/FLEditor examples. Archive numbers are assigned consecutively only when an archive is actually produced; any fix consumes the next number.
