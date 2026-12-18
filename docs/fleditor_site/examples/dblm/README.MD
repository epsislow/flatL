# DBLM practical workflow (FLEditor)

Open `21_practical_workflow.fl` in FLEditor and Run it with a WASM build that
includes DBLM (`make -f Makefile.wasm dblm=1`). The project must also contain
`products.jsonl` beside the program, as it does in this example folder.

The program opens the demo LMDB with a 16 MiB map (`mapSize`) so index builds do
not hit `MDB_MAP_FULL` on WASM’s default 1 MiB capacity. If an old environment
still panics, remove the `products-demo.lmdb` folder from the project and Run again.

The program resets its dedicated demo environment so every run is repeatable.
It imports the JSONL fixture, creates and builds `by_status` and `by_category`,
runs a nested AND/OR query, writes the complete `EXPLAIN ANALYZE` result to
`query-analysis.jsonl`, and demonstrates `delWhere`, `delPrefixKeys`, `clear`,
and `reset`.

**WASM storage note:** With a current FLEditor build, LMDB environment
directories can be registered as IndexedDB project assets (`kind: lmdb`, bundle
format `FLM1`). After Run, FLEditor persists environments under
`/__flatl_lmdb__` the same way SQLite uses `/__flatl_sqlite__`. Create or
import an environment path in the project explorer, then open it from FlatL with
a relative path (for example `products-demo.lmdb`). Ordinary JSONL and report
files remain regular MEMFS project files.

# DBLM query budget options

Open `23_query_budget_options.fl` in FLEditor and run it with a WASM build
that includes DBLM (`make -f Makefile.wasm dblm=1`). It demonstrates the
`queryMaxCandidates` and `queryMaxBytes` options passed to `dblm.open()`. The
example resets its dedicated database before creating the sample records and
secondary indexes, so repeated runs are deterministic.

# DBLM online rebuild journal telemetry

Open `24_rebuild_journal_telemetry.fl` in FLEditor and run it with a WASM
build that includes DBLM (`make -f Makefile.wasm dblm=1`). It demonstrates
`journalEntries` and `journalBytes` while online rebuild writes, updates and
deletes are being journaled and replayed. The example uses its own database
and should be run from a clean project filesystem for repeatable results.

# DBLM online rebuild journal limits

Open `25_rebuild_journal_limits.fl` in FLEditor and run it with a WASM build
that includes DBLM (`make -f Makefile.wasm dblm=1`). It demonstrates the
per-rebuild `rebuildJournalMaxEntries` and `rebuildJournalMaxBytes` options.
Both limits default to zero (unlimited); an over-limit write fails atomically
with `dblm.rebuild.journal_limit` rather than dropping a delta entry.

# DBLM LMDB storage and map-capacity telemetry

Open `26_storage_stats.fl` in FLEditor and run it with a WASM build that
includes DBLM (`make -f Makefile.wasm dblm=1`). It compares the online rebuild
journal's logical `journalBytes` with `dblm.storageStats()` map capacity,
`data.mdb` file length, page extent, and the `usedPercent` / `freePercent`
indicators. The percentages describe page-extent usage relative to the
configured map, not live payload occupancy or a guarantee that a write will
fit. `dataFileBytes` is file length, not filesystem-allocated blocks;
`usedBytes` is a page-extent estimate, not live payload bytes. Automatic map
growth and transparent `MDB_MAP_FULL` retries are not enabled.

# DBLM safe process-local map growth

Open `27_map_grow.fl` in FLEditor and run it with a WASM build that includes
DBLM (`make -f Makefile.wasm dblm=1`). It grows the shared process-local map
with `dblm.mapGrow()` after opening two handles, writes once to persist the
larger size in LMDB metadata, and verifies the size after reopen. Map growth
is rejected while any local LMDB transaction is active. A different process
must adopt a persisted larger map after LMDB reports `MDB_MAP_RESIZED`; DBLM
does not yet perform that cross-process refresh or automatically retry
`MDB_MAP_FULL` writes.

# DBLM map-growth transaction policies

Open `28_map_grow_modes.fl` in FLEditor and run it with a WASM build that
includes DBLM (`make -f Makefile.wasm dblm=1`). It demonstrates `noActivity`
(mode `0`) and `wait` (mode `2`) with a bounded timeout. The wait mode is useful
when another native thread/runtime may still own a transaction. In a
single-threaded WASM build it succeeds when the environment is already idle;
it cannot block waiting for another task to finish on the same execution thread.
Mode `1` (`force`) aborts eligible local transactions and invalidates their handles; a foreign-thread write transaction must finish on its owner thread before force can proceed.


# Force map growth

Open `29_map_grow_force.fl` to see mode `1` (`force`). It aborts every active
DBLM transaction for the shared process-local environment, closes associated
cursors, and discards uncommitted writes. Any later transaction/cursor operation
using an invalidated handle fails with `dblm.resize.force.started`. This is a
destructive operation; use it only when discarding all active work is intended.
A write transaction owned by another OS thread cannot be aborted cross-thread;
force returns `dblm.mapGrow.force.thread_busy` without changing the map, so let
that writer commit/abort and retry. It does not affect transactions in other
processes.

# DBLM resize lifecycle events

Open `30_resize_events.fl` in FLEditor with a DBLM-enabled build. It subscribes
through `task.spawnFor(db, 'dblm', ...)` to `started`, `finished`, and `error`
notifications, then checks the latest snapshot with `dblm.resizeState(db)`.
Every event carries the same payload: `resizeId`, `mode`, `status`,
`oldMapSize`, `newMapSize`, and `errMsg`. The DB handle is resolved to the
process-local environment source so subscriptions from separate task VMs that
open the same LMDB environment can observe the same resize. The event handlers
run asynchronously through the task scheduler.


# Scheduler-native resize waiting

Open `31_wait_resize.fl` in FLEditor with a DBLM-enabled build. It starts a
resize in another task and calls `dblm.waitResize(db, timeoutMs)` from the
current task. The wait parks the task in the scheduler instead of blocking a
worker thread. It returns the terminal `finished` / `error` snapshot, or a
`timeout` snapshot without cancelling the resize. An omitted or zero timeout
waits indefinitely. If no resize is active, the latest `idle` or terminal
snapshot is returned immediately.
