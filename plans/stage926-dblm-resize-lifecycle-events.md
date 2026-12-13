# Stage926 — DBLM resize lifecycle events and state snapshot

## Goal

Make the completion of `dblm.mapGrow()` observable by other tasks using the existing `task.spawnFor()` event broker. Add a non-blocking state API so tasks that subscribe after an event can still inspect the most recent resize outcome.

## Public API and event contract

- Subscribe with `task.spawnFor(db, 'dblm', 'resize.started', #handler)`, and `task.spawnFor(db, 'dblm', 'resize.finished', #handler)` / `task.spawnFor(db, 'dblm', 'resize.error', #handler)`.
- `db` is the caller VM's DBLM handle. `task.spawnFor()` resolves it to a process-local event-source identity for the shared LMDB environment. Handles opened by different task VMs for the same environment therefore map to the same event source.
- The event names are `resize.started`, `resize.finished`, and `resize.error`. The payload `status` remains `started`, `finished`, or `error`. All three event names carry one identical payload: `resizeId`, `mode`, `status`, `oldMapSize`, `newMapSize`, and `errMsg`.
- `newMapSize` is always the requested map size. `errMsg` is `null` for `started` and `finished`, and contains the error reason for `error`.
- An attempted resize that passes DB-handle/size validation and is not an equal-size no-op emits one `started` event and exactly one terminal event (`finished` or `error`). Equal-size no-ops and argument/handle validation failures emit no lifecycle events.
- Event handlers are queued through the existing runtime event broker and executed asynchronously by the scheduler, outside the DBLM resize critical section.
- `dblm.resizeState(db)` returns the same fields as a lifecycle event. It reports `idle` before the first resize, `started` while one is active, and the most recent terminal `finished` or `error` state afterward. It is a non-blocking snapshot.

## Implementation

- Added a generation-scoped event-source ID to each published process-wide LMDB environment; this avoids reusing a stale subscription source when a registry slot is later reopened.
- Added resize lifecycle state to the process-wide environment registry, protected by the existing DBLM registry mutex. Concurrent resize requests against the same environment are rejected with `dblm.mapGrow.resize_busy`.
- Added the `dblm.resizeState` native and its object payload contract.
- Added a runtime task-bridge event publication callback and integrated DBLM lifecycle publication with the existing `task.spawnFor()` broker.
- Special-cased `task.spawnFor(db, 'dblm', ...)` to resolve the DB handle to its environment event-source ID; other source kinds are unchanged.
- Added Native and FLEditor example `30_resize_events.fl`.

## Tests

- #129 exercises the initial `idle` snapshot, `resize.started`/`resize.finished` event delivery, handler completion through scheduler waits, and the terminal `resizeState` snapshot.
- Existing DBLM map-growth and force regressions #112–128 remain unchanged.

## Deferred follow-up

`dblm.waitResize(db, timeoutMs?)` is not implemented in this stage. It requires a scheduler-native wait/wakeup path that is race-free when resize completes before the waiter parks, and must not block an OS worker or use polling. Implement it as a separate follow-up stage using the same environment identity and terminal lifecycle state. Cross-FlatRuntime event fan-out and cross-process `MDB_MAP_RESIZED` adoption are also not added here; `task.spawnFor` remains scoped to the FlatRuntime that owns the subscription.
