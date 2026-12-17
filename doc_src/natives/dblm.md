# Native module `dblm`

LMDB-backed ordered key/value storage. `dblm` is independent from `dbsl` (SQLite) and uses the vendored LMDB 0.9.90 engine in `external/lmdb/liblmdb/`.

Declare before use:

```flat
use native dblm
```

The key/value layer stores binary-safe FlatL STRING values. Use the `bytes` module when constructing or inspecting binary payloads; values are not automatically parsed when stored. The `*` byte is reserved for DBLM query/selector syntax and is rejected in every newly written primary key, regardless of Key Tags configuration (`dblm.key.wildcard_reserved`). This does not prevent using `*` in selector syntax such as `=user/*`; it is not a stored key byte. `dblm.find()` and filtered `dblm.count()` evaluate `JSON_QUERY` against values in the environment's selected `jsonFormat`. Format 0 is the legacy JSON-text representation and retains its UTF-8 text fallback. Format 1 stores FLJ1 binary JSON and evaluates queries directly through validated zero-copy accessors; it accepts strict JSON input only. Invalid UTF-8 and binary format-0 values remain non-queryable. Stored LMDB bytes are never rewritten.

## Environment lifecycle

### `dblm.open(path, options?)`

Opens an LMDB environment and returns a numeric handle. `path` identifies an **environment directory**, not a SQLite-style database file. The directory is created when it does not exist. The default LMDB database (`MDB_dbi` 0) is used by this first API slice. `:memory:` is not supported by LMDB.

The optional second argument is an options object. Supported properties are `mapSize`, `queryMaxCandidates`, `queryMaxBytes`, `rebuildJournalMaxEntries`, `rebuildJournalMaxBytes`, `keyTagMode` (also accepted as `keyTagsMode`), `numericKeyIndex`, `indexCache`, and `jsonFormat`:

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb', {
    mapSize: 268435456,
    queryMaxCandidates: 1048576,
    queryMaxBytes: 134217728,
    rebuildJournalMaxEntries: 262144,
    rebuildJournalMaxBytes: 67108864,
    keyTagMode: 1,
    numericKeyIndex: 0,
    jsonFormat: 0
  })
  dblm.close(db)
  OK
```

- `mapSize` requests an LMDB memory-map capacity in **bytes** (the example is 256 MiB); it is not a filesystem quota. If omitted, a new environment uses LMDB's default and an existing environment uses its persisted map size. A request smaller than the environment's current map size is rejected rather than shrinking it.
- `queryMaxCandidates` sets the maximum number of primary-key candidates materialized by JSON-index and Key Tags candidate planning, including intersection/union operations. The default is **262,144**.
- `queryMaxBytes` sets the byte budget for query-planner candidate materialization, including candidate descriptors, packed primary-key storage, membership structures, and temporary sort storage. The default is **64 MiB**. It is a per-query working-memory budget, not a database-size limit.
- `rebuildJournalMaxEntries` sets the maximum distinct primary keys retained by each active online rebuild journal. `rebuildJournalMaxBytes` sets its maximum logical encoded bytes (primary-key bytes plus journal-value bytes). Both default to **0 (unlimited)** to preserve existing behavior. These are per-index-rebuild limits, not aggregate limits across all indexes or LMDB physical page quotas.
- `keyTagMode` accepts **0** (disabled, default) or **1** (Boolean/Integer/String Key Tags enabled). The selected mode is persisted in the environment's version-3 internal settings record. Stage945 FKT1 and FKT2 settings records are upgraded transactionally on open; older binaries reject the newer format rather than misinterpreting the new internal DBIs. Reopening a mode-1 database with mode 0 (including omitting the option) fails with `dblm.open.key_tag_mode_mismatch`; handles sharing an already-open environment must use the same mode and otherwise fail with `dblm.open.key_tag_mode_busy`. A legacy database with no mode setting can be upgraded from mode 0 to mode 1 only after every existing primary key passes the Stage941 segment parser; close all handles to that environment before changing the mode. The validation scan fails open with the parser's `dblm.key_tag.syntax:*` diagnostic if a legacy key is malformed. With mode 1, every new `dblm.set()` primary key is parsed and validated before the write transaction begins; malformed tags reject the complete write. A leading-`#` key opts out and remains valid.
- `jsonFormat` accepts **0** (default) or **1** and is persisted per environment. Format 0 preserves the historical primary-value representation and JSON_QUERY text fallback. Format 1 stores strict JSON as FLJ1 binary JSON. Format-1 `find()`, filtered `count()`, `delWhere()`, and `explainAnalyze()` evaluate JSON_QUERY directly against the binary record through `flat_json_binary` views; query-time path traversal and scalar comparisons do not decode a complete `FlatValue` tree. Only rows actually returned by `find()` are decoded to the established public `{key, value}` result shape. `dblm.get()` retains its public JSON-text return behavior: in format 1 it validates and decodes the FLJ1 value and serializes it to JSON text; it never exposes the FLJ1 storage bytes. The returned text is canonical compact JSON, so insignificant source whitespace and original numeric spelling are not preserved. Missing keys still return `null`. Format 0 continues returning the stored text unchanged. Reopening an environment with a different format fails with `dblm.open.json_format_mismatch`, including when another handle to that environment is already active. Format 1 rejects non-JSON writes instead of treating arbitrary UTF-8 text as a JSON string. Invalid/corrupted FLJ1 records do not match a JSON_QUERY expression. `jsonFormat: 2` is reserved and cannot be used for writes.
- `keyTagsMode` is an additive plural alias for `keyTagMode`; if both names are supplied with different values, the option parser rejects them. `numericKeyIndex` accepts **0** (default) or **1** and requires Key Tags mode 1. Stage970 persists the selected mode in the version-3 Key Tags settings record and creates the ordered `MDB_DUPSORT` numeric-index DBI. Stage971 adds atomic integer-tag posting maintenance to `set`, `del`, `delPrefixKeys`, `delWhere`, and `clear`, plus the resumable `numericIndexBuild` backfill APIs. Stage972 uses the numeric B-tree for signed-integer `>`, `>=`, `<`, `<=`, and inclusive `between` Key Tags predicates only after the numeric backfill is `READY`; equality continues through the collision-checked Key Tags hash path. Until READY, the existing Key Tags dictionary scan remains the fallback. The numeric index is exclusively for primary-key Key Tags and does not change JSON secondary-index behavior. Reopening an environment with the numeric index enabled but omitted/disabled fails with `dblm.open.numeric_key_index_mismatch`; handles sharing an active environment must agree or fail with `dblm.open.numeric_key_index_busy`. `reset()` recreates an empty numeric DBI and returns it to `BUILD_REQUIRED`.

When mode 1 is active, DBLM also maintains Key Tags postings in the same LMDB write transaction as the primary record. `__flat_dblm_keytags_v1` is an `MDB_DUPSORT` postings DBI: its 8-byte key is a stable internal tag ID and each duplicate value is a primary key. `__flat_dblm_keytag_hash_v1` is an `MDB_DUPSORT` collision-bucket lookup from a 128-bit tag hash to tag IDs; the full canonical tag bytes are stored in `__flat_dblm_keytag_records_v1` and compared on lookup, so a hash collision cannot merge distinct tags. Canonical tag values are stored as DBI values, not LMDB keys, so their canonical encoding can exceed LMDB’s key-size limit; primary keys themselves remain subject to LMDB’s maximum key size. `dblm.set()`, `dblm.del()`, `dblm.delPrefixKeys()`, `dblm.delWhere()`, and `dblm.clear()` maintain postings transactionally. Aborted explicit transactions roll back posting and dictionary changes together with primary data. `dblm.reset()` drops and recreates the three Key Tags DBIs and resets tag IDs while preserving `keyTagMode`. The tag dictionary may retain tag definitions after individual deletes or `clear()`; postings for deleted keys are removed. Mode-0 to mode-1 upgrade still does not synchronously backfill old records. Use `dblm.keyTagRebuildStart()` and bounded `dblm.keyTagRebuildStep()` calls to populate postings for keys that existed before mode 1 was enabled; the persisted status reaches `READY` only in the same commit as the final backfill batch. Once backfill is `READY`, Key Tags postings are eligible for bounded candidate planning in `find()`, filtered `count()`, and `delWhere()`; the full Key Tags and JSON predicates remain authoritative.

`mapSize`, `queryMaxCandidates`, and `queryMaxBytes` must be positive, exactly representable integers supported by the platform; `queryMaxCandidates` must also fit the candidate-position representation. `keyTagMode`/`keyTagsMode` and `numericKeyIndex` must be exactly 0 or 1; `numericKeyIndex: 1` requires Key Tags mode 1. The two rebuild journal limits accept non-negative exactly representable integers; zero disables that limit. Unknown properties, non-object options, negative, fractional, and out-of-range values are rejected with `dblm.open.options`. Calls to `dblm.open(path)` remain source-compatible and use the defaults above.

The requested size is applied after LMDB opens the environment (so existing persisted capacity is known) and before DBLM starts its first transaction. A successful DBLM initialization/write transaction commit persists a map-size increase according to LMDB's rules. DBLM does not automatically grow or retry after `MDB_MAP_FULL`.

### `dblm.mapGrow(db, newMapSize, mode?, timeoutMs?)`

Grows the LMDB map for the process-wide environment shared by all DBLM handles and returns `true`. `newMapSize` must be a positive, exactly representable integer supported by the platform. A value equal to the current map size is a successful no-op; a smaller value is rejected with `dblm.mapGrow.not_larger`.

`mode` defaults to `0`:

- `0` (`noActivity`): fail immediately with `dblm.mapGrow.busy` if any process-local LMDB transaction is active. Otherwise resize immediately.
- `1` (`force`): abort active DBLM transactions for this environment in the current process, including transactions owned by other VM instances and tasks. All associated cursors are closed. Uncommitted writes are discarded. The transaction and cursor handles become permanently invalid for the lifetime of their VM; every later operation using one of those handles fails with the panic reason `dblm.resize.force.started`.
- `2` (`wait`): wait for active transactions to finish normally. New transactions are not blocked while waiting. Once the active count reaches zero, DBLM holds the registry mutex across the remap so a new transaction cannot race into the resize window.

`timeoutMs` is optional and applies only to `wait`. Zero (the default) waits indefinitely; a positive value bounds the wait and returns `dblm.mapGrow.timeout` without resizing when it expires. If the calling task itself owns a transaction or cursor on this environment, `wait` returns `dblm.mapGrow.self_busy` rather than waiting on its own transaction. In single-threaded Emscripten builds, a non-idle `wait` returns `dblm.mapGrow.wait.unsupported`, because blocking the only execution thread would prevent the transaction owner from making progress.

A resize attempt that passes handle/size validation and is not an equal-size no-op publishes lifecycle events through the existing `task.spawnFor()` event broker. Register with the DB handle as `sourceId` and `sourceKind = 'dblm'`:

```flat
startedSub = task.spawnFor(db, 'dblm', 'resize.started', #onResize)
finishedSub = task.spawnFor(db, 'dblm', 'resize.finished', #onResize)
errorSub = task.spawnFor(db, 'dblm', 'resize.error', #onResize)
```

The runtime resolves the VM-local DB handle to a process-local environment event source, so subscriptions from separate task VMs that open the same environment receive the same lifecycle events. Each event has the same payload fields: `resizeId`, `mode`, `status`, `oldMapSize`, `newMapSize` (the requested size), and `errMsg` (`null` unless the resize failed). `status` is `started`, `finished`, or `error`. A started attempt emits exactly one terminal event; equal-size no-ops and argument/handle validation failures emit no events. Event handlers are dispatched asynchronously by the scheduler and are not executed inside the resize critical section.

### `dblm.resizeState(db)`

Returns the latest resize lifecycle snapshot using the same fields as the event payload. `status` is `idle` before the first resize attempt, `started` while one is active, and `finished` or `error` after it terminates. The state remains available after completion so a task that subscribes late can inspect the most recent result. This API is a non-blocking snapshot; it does not wait for an active resize.

### `dblm.waitResize(db, timeoutMs?)`

Waits for the resize that is active when the call is made and returns its lifecycle payload. If no resize is active, it returns the latest snapshot immediately (`idle`, `finished`, or `error`). The returned object has the same fields as `dblm.resizeState()`. If the timeout expires, it returns the same snapshot with `status = "timeout"` and `errMsg = null`; the resize continues and is not cancelled. An omitted or zero timeout waits indefinitely; a positive timeout is in milliseconds (maximum seven days).

This call is available from a FlatRuntime-managed task. It parks the calling task in the scheduler and does not occupy a worker thread while waiting. The resize operation signals matching scheduler waiters directly after recording its terminal state, independently of application event-handler delivery. The scheduler also wakes the task when its timeout expires. A bounded completion history closes the race where the resize finishes after the initial state read but before waiter registration, including when a later resize has already started. Scheduler wakeups are scoped to the FlatRuntime instance performing the resize; cross-FlatRuntime wait fan-out is not currently provided. It uses neither polling nor `sleep`.

The operation coordinates only transactions in this process. `force` first prevents new DBLM native operations from entering and waits for DBLM native calls already in progress to leave; this is a short safety gate around abort/remap, not a pause-and-resume strategy for application tasks. It then aborts the registered transactions and closes their cursors across all VM instances. A force request fails with `dblm.mapGrow.force.busy` if the runtime cannot account for every active transaction, rather than resizing with an unknown transaction still active.

LMDB write transactions remain bound to their creating OS thread. If a target write transaction belongs to a different OS thread than the caller, force fails before aborting anything with `dblm.mapGrow.force.thread_busy`; let that writer finish on its owner thread, then retry force. DBLM opens environments with `MDB_NOTLS` so idle read-only transactions/cursors can be safely closed by the force caller; DBLM still enforces the original task/thread ownership for ordinary transaction use. Multiple DBLM handles for the same environment are allowed; they all observe the new mapping. Other processes are not paused or aborted by this API.

LMDB applies the larger mapping immediately in the current process. The larger size is persisted to the environment metadata only after a successful write transaction commit. Other processes that later receive `MDB_MAP_RESIZED` must adopt the new size with LMDB's zero-size `mdb_env_set_mapsize()` procedure; DBLM cross-process refresh is not yet implemented.

This API does not retry `MDB_MAP_FULL`. After an implicit operation fails with `MDB_MAP_FULL`, call `dblm.mapGrow()` and retry at the application level. For an explicit transaction, end it normally before using `noActivity` or `wait`; use `force` only when intentionally discarding active transactions for that environment in this process. A foreign-thread write transaction must finish on its owner thread before force can proceed. DBLM never replays arbitrary user operations automatically.

### `dblm.storageStats(db)`

Returns a point-in-time, environment-wide capacity snapshot:

```flat
stats = dblm.storageStats(db)
io.outln('map bytes: ', stats.mapSize)
io.outln('allocated extent: ', stats.usedBytes)
io.outln('remaining map: ', stats.freeMapBytes)
io.outln('used: ', stats.usedPercent, '%')
io.outln('free: ', stats.freePercent, '%')
io.outln('page size: ', stats.pageSize)
```

The result also includes `usedPercent` and `freePercent`, plus `dataFileBytes` (the current `data.mdb` file length), `lastPage`, `lastTxnId`, `maxReaders`, `numReaders`, and primary-DB-only page/entry counters: `mainBranchPages`, `mainLeafPages`, `mainOverflowPages`, and `mainEntries`. The primary DBI also contains DBLM internal named-DBI descriptors, so `mainEntries` is not identical to the public record count returned by `dblm.count()`. `usedBytes` is `(lastPage + 1) * pageSize`, i.e. the LMDB data-file page extent estimate; it is **not** live key/value payload bytes or free-list-adjusted usage. `dataFileBytes` is the file's logical length, not filesystem-allocated disk blocks or available disk space. `freeMapBytes` is `max(mapSize - usedBytes, 0)`, the remaining extent within the configured map, not a guarantee that a transaction of that size can commit. `usedPercent` and `freePercent` are complementary percentages derived from `usedBytes` and `freeMapBytes` relative to `mapSize`; `usedPercent` is capped at 100% to match the clamped free-space value, and `freePercent` is 0% when the page extent reaches or exceeds the map. Both are `null` if `mapSize` is zero. They describe page-extent usage, not live payload occupancy. These values are intended to distinguish actual data-file length, mapped capacity, and page extent from the online rebuild journal's logical `journalBytes`.

`MDB_MAP_FULL` remains a normal write-transaction failure. DBLM does not transparently retry a failed operation or explicit transaction. Use `dblm.mapGrow()` after the failed implicit write has returned (or after aborting an explicit transaction) to enlarge the current process mapping, then retry the application operation explicitly. DBLM never replays arbitrary user operations automatically.

Multiple FlatL handles opened for the same canonical directory in one process share one underlying `MDB_env`, because LMDB does not permit opening the same environment more than once in a process. Each handle must still be closed independently. For an already shared environment, an omitted option or a request matching its active capacity is accepted; a smaller request is rejected, and a larger request fails with `dblm.open.map_size_busy`. Use `dblm.mapGrow()` to enlarge an already published process-wide environment with the desired transaction-activity policy.
Query limits are also environment-wide because all handles share the same database and planner policy. Every handle opened for an already shared environment must specify the same effective `queryMaxCandidates` and `queryMaxBytes` values; a mismatch fails with `dblm.open.query_limits_busy`. Rebuild journal limits are likewise environment-wide; a mismatch fails with `dblm.open.rebuild_journal_limits_busy`. `keyTagMode` must also match the active process-wide environment; a mismatch fails with `dblm.open.key_tag_mode_busy`. Close all handles before reopening with different limits or mode. Reaching either query budget abandons candidate materialization and uses the correctness-preserving primary scan fallback; it does not truncate query results. Single-index streaming queries do not need to materialize the complete candidate set and are not constrained by the candidate-count budget.

See `examples/dblm/22_map_size_options.fl`, `examples/dblm/25_rebuild_journal_limits.fl`, `examples/dblm/26_storage_stats.fl`, `examples/dblm/27_map_grow.fl`, `examples/dblm/28_map_grow_modes.fl`, `examples/dblm/29_map_grow_force.fl`, and `examples/dblm/30_resize_events.fl`, `examples/dblm/31_wait_resize.fl`, plus the mirrored FLEditor examples.

### `dblm.close(db)`

Releases a handle and returns `true`. Environments still referenced by another `dblm.open()` handle remain open. Any handles left open when their VM terminates are closed automatically.

## Key/value operations

Keys must be non-empty STRING/BYTES values and must fit LMDB's configured maximum key length. Values may be empty and may contain arbitrary bytes, including NUL. The module copies values into FlatL-owned memory before ending the read transaction; no LMDB-mapped pointer escapes its transaction.

| Function | Signature | Returns | Behavior |
|---|---|---|---|
| `dblm.get` | `dblm.get(db, key)` | STRING or `null` | Read a value; missing keys return `null`. |
| `dblm.getVal` | `dblm.getVal(dbOrTransaction, key)` | JSON value | Decode a format-1 FLJ1 record to a FlatL JSON value without serializing to text; missing keys panic. |
| `dblm.getPath` | `dblm.getPath(dbOrTransaction, key, path)` | JSON text STRING or `null` | Read a value using the DBLM JSON path syntax; works with every internal JSON format. |
| `dblm.getPathVal` | `dblm.getPathVal(dbOrTransaction, key, path)` | JSON value | Read a path on a format-1 record as a FlatL JSON value; missing keys or paths panic (`null` JSON remains a stored value). |
| `dblm.setPath` | `dblm.setPath(dbOrTransaction, key, path, jsonValue)` | BOOL | Replace a value, create a final object property, or insert at an array edge using `[<]` / `[>]`. |
| `dblm.setPathVal` | `dblm.setPathVal(dbOrTransaction, key, path, value)` | BOOL | Same path semantics as `setPath`, but accepts a FlatL JSON value and stores FLJ1 (`jsonFormat: 1` only). |
| `dblm.setVal` | `dblm.setVal(dbOrTransaction, key, value)` | BOOL | Insert or replace a format-1 record from a FlatL JSON value (encode FLJ1; no JSON text input). |
| `dblm.delPath` | `dblm.delPath(dbOrTransaction, key, path)` | BOOL | Delete an object property or array element, including the first `[<]` or last `[>]` element. |
| `dblm.set` | `dblm.set(db, key, value)` | BOOL | Insert or replace a value. |
| `dblm.del` | `dblm.del(db, key)` | BOOL | Delete a key; returns `false` if it did not exist. |
| `dblm.has` | `dblm.has(db, key)` | BOOL | Test key existence. |
| `dblm.count` | `dblm.count(db)` | NUMBER | Count all records in the default database. |
| `dblm.sync` | `dblm.sync(db)` | BOOL | Force environment data to stable storage. |
| `dblm.storageStats` | `dblm.storageStats(db)` | OBJECT | Report LMDB map capacity, data-file length, page extent and percentages, reader counts, and primary-DB page/entry statistics. |
| `dblm.resizeState` | `dblm.resizeState(db)` | OBJECT | Return the latest resize lifecycle snapshot without waiting. |
| `dblm.waitResize` | `dblm.waitResize(db, timeoutMs?)` | OBJECT | Park the calling task until the active resize finishes or the timeout expires. |
| `dblm.mapGrow` | `dblm.mapGrow(db, newMapSize, mode?, timeoutMs?)` | BOOL | Grow the process-local map using `noActivity`, reserved `force`, or `wait` transaction policy. |
| `dblm.delWhere` | `dblm.delWhere(db, keysSelector, query)` | NUMBER | Delete all records matching the selector and `JSON_QUERY`; returns the number deleted. The selection and deletions run in one write transaction. |
| `dblm.delPrefixKeys` | `dblm.delPrefixKeys(db, prefix)` | NUMBER | Delete all records whose keys begin with the byte/string prefix; returns the number deleted. |
| `dblm.clear` | `dblm.clear(db)` | NUMBER | Delete all public records while preserving index definitions and READY state; returns the number deleted. |
| `dblm.reset` | `dblm.reset(db)` | BOOL | Destructively clear all public records and remove all index definitions, leaving the same path ready for fresh use. |


Each convenience write uses one LMDB write transaction; each read uses a read-only transaction. LMDB's normal durability defaults are retained: `MDB_WRITEMAP` and `MDB_NOSYNC` are not enabled.

Bulk delete operations use a single LMDB write transaction for selection and deletion. `delWhere()` accepts the same `keyQuery` selector/Key Tags expression as `find()` and filtered `count()`, plus a JSON_QUERY expression. It can use READY JSON scalar indexes or READY Key Tags postings to build bounded candidates. The complete Key Tags evaluator remains authoritative; JSON_QUERY is re-evaluated for candidate supersets and residual predicates. When a format-1 plan consists entirely of exact equality postings and covers the complete JSON_QUERY tree, the postings themselves prove the predicate and the redundant FLJ1 recheck and primary-value fetch are skipped. The key selector is applied before a candidate is accepted for deletion. When an indexed plan is usable, matching primary keys are retained in a packed arena capped at 64 MiB (including key descriptors). If no safe indexed candidate plan exists, planner materialization exceeds its limits, or the packed deletion-key collector reaches its cap, `delWhere()` falls back to evaluating and deleting records directly from a primary LMDB write cursor in the same transaction. The cursor path does not build an application-side key list: it removes the current primary record and its secondary-index postings before advancing. `delPrefixKeys()` and `clear()` always use this streaming cursor path. A failure aborts the transaction and leaves the database unchanged.

For `find()`, a single READY-index equality lookup streams posting keys directly into the result evaluator and stops when the requested page is full. A pure AND tree containing two or more READY equality indexes can merge all of its sorted LMDB duplicate-posting cursors directly, without materializing candidate lists; this cursor-to-cursor path is independent of `queryMaxCandidates` and uses memory proportional to the number of participating indexes, not the number of matches. The multi-way merge repeatedly advances streams below the current maximum key, emits a primary record only when every cursor agrees, and stops as soon as any stream is exhausted or the result evaluator requests early termination. `explainAnalyze()` reports per-index `cursorReads` and the root operation's `mergeSteps`; leaf operations use `strategy = "cursor_input"`, while the root uses `cursor_merge` or `multiway_cursor_merge`. OR trees and plans containing unsupported operations continue to use the bounded candidate-set executor. `delWhere()` uses the packed deletion-key arena only for a successfully materialized indexed plan and switches to the cursor-delete path on planner/collector limits.

`clear()` keeps all JSON index definitions and their READY status, but removes their entries as records are deleted. With `keyTagMode: 1`, it also removes every Key Tags posting for the deleted records; the tag dictionary is retained for reuse. `reset()` is intentionally destructive and cannot be undone with `dblm.abort()`: in one LMDB write transaction it removes all public records, drops every internal secondary-index DBI (including online-rebuild generations), drops the catalog and rebuild-metadata DBIs, and drops/recreates the Key Tags postings, hash, and tag-record DBIs; when `numericKeyIndex: 1` is configured, it preserves the currently empty numeric-index DBI and resets its state to `BUILD_REQUIRED`. It removes the next-tag-ID counter but retains the separate persistent Key Tags settings DBI, so `keyTagMode` survives reset. The same environment path and handle remain usable. It does not unlink `data.mdb` or `lock.mdb`; LMDB reuses or reclaims their pages according to its normal storage behavior. Reset requires exclusive ownership of the environment in the current process: it rejects other open DB handles, active transactions, and active cursors with `dblm.reset.busy`. Coordinate reset with any other process that may be using the same environment.

## Explicit transactions

`dblm.begin(db, mode?)` opens an explicit transaction and returns a transaction handle. `mode` is `"write"` (the default) or `"read"`. The existing KV functions accept either a database handle or a transaction handle as their first argument, so the same `get`, `set`, `del`, `has`, and `count` operations can be grouped atomically:

- `dblm.commit(tx)` commits and releases the transaction.
- `dblm.abort(tx)` rolls back and releases the transaction.
- `dblm.begin(db, "read")` creates a stable read snapshot. Writes through that handle are rejected.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  tx = dblm.begin(db, 'write')
  dblm.set(tx, 'product/101', '{"stock":12}')
  dblm.set(tx, 'product/102', '{"stock":8}')
  dblm.commit(tx)

  read_tx = dblm.begin(db, 'read')
  first = dblm.get(read_tx, 'product/101')
  dblm.commit(read_tx)
  dblm.close(db)
  OK
```

For write transactions, DBLM lazily reads and validates the secondary-index catalog on the first `set` or `del`, then reuses those definitions for subsequent writes in the same transaction. The cache belongs to that transaction's LMDB snapshot, so it cannot leak definitions across transactions or across schema changes. It is released on commit, abort, or runtime teardown. This removes repeated catalog cursor scans from batches such as loops of `dblm.set(tx, ...)` while preserving the existing atomic maintenance of every READY index. Convenience writes using a DB handle retain their existing one-operation transaction behavior.

Transaction handles are bound to the FlatL task and OS thread that created them. They cannot be transferred to another task/thread. Keep write transactions short and do not yield or wait while one is open: LMDB serializes writers per environment. A second write transaction on the same environment and OS thread is rejected instead of deadlocking. An active transaction holds its own environment reference, so closing the originating DB handle does not invalidate it. Any uncommitted transactions are aborted automatically when the owning VM/task is destroyed, including normal completion, panic and cancellation cleanup.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.set(db, 'product/101', '{"name":"Keyboard","stock":12}')
  value = dblm.get(db, 'product/101')
  io.outln(value)
  io.outln(dblm.count(db))
  dblm.sync(db)
  dblm.close(db)
  OK
```

## Ordered cursors

`dblm.cursor(dbOrTransaction)` opens a cursor and returns a cursor handle. A cursor opened from a DB handle owns a separate read-only transaction and therefore reads from a stable snapshot until the cursor is closed. It also retains the environment, so the originating DB handle may be closed while the cursor remains active.

A cursor opened from an explicit transaction borrows that transaction. Close the cursor before calling `dblm.commit(tx)` or `dblm.abort(tx)`; ending a transaction with open cursors is rejected with `dblm.tx.cursor_open`.

| Function | Signature | Returns | Behavior |
|---|---|---|---|
| `dblm.cursor` | `dblm.cursor(dbOrTransaction)` | NUMBER | Open an ordered cursor. |
| `dblm.first` | `dblm.first(cursor)` | BOOL | Move to the first record; `false` when empty. |
| `dblm.last` | `dblm.last(cursor)` | BOOL | Move to the last record; `false` when empty. |
| `dblm.next` | `dblm.next(cursor)` | BOOL | Move to the next record; `false` at the end. |
| `dblm.prev` | `dblm.prev(cursor)` | BOOL | Move to the previous record; `false` at the beginning. |
| `dblm.seek` | `dblm.seek(cursor, key)` | BOOL | Move to the first key greater than or equal to `key` (LMDB `MDB_SET_RANGE`). |
| `dblm.cursorKey` | `dblm.cursorKey(cursor)` | STRING | Copy the current record's key. Requires a valid cursor position. |
| `dblm.cursorValue` | `dblm.cursorValue(cursor)` | STRING | Copy the current record's value. Requires a valid cursor position. |
| `dblm.cursorClose` | `dblm.cursorClose(cursor)` | BOOL | Close the cursor and release its snapshot/environment reference if owned. |

Cursor handles, like transaction handles, are bound to their creating FlatL task and OS thread. Keys and values are copied into FlatL-owned memory; LMDB-mapped pointers never escape the cursor operation. Always close cursors explicitly; VM teardown closes any remaining cursors before aborting transactions and releasing DB handles.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.set(db, 'product/101', 'Keyboard')
  dblm.set(db, 'product/102', 'Mouse')
  cur = dblm.cursor(db)
  dblm.first(cur)
  io.outln(dblm.cursorKey(cur))
  io.outln(dblm.cursorValue(cur))
  dblm.next(cur)
  io.outln(dblm.cursorKey(cur))
  dblm.cursorClose(cur)
  dblm.close(db)
  OK
```


## Key queries and JSON queries

### Format-1 value API (`setVal` / `getVal` / `setPathVal` / `getPathVal`)

These functions are available only when the environment was opened with `jsonFormat: 1`. Using them on `jsonFormat: 0` panics with `dblm.setVal.jsonFormat`, `dblm.getVal.jsonFormat`, `dblm.setPathVal.jsonFormat`, or `dblm.getPathVal.jsonFormat`. They accept the same database or explicit transaction handle as the text JSON APIs.

`dblm.setVal(dbOrTransaction, key, value)` stores a FlatL JSON value as FLJ1. The value must already be JSON-shaped (`null`, booleans, numbers, strings, arrays, or objects); arbitrary strings are not coerced.

`dblm.getVal(dbOrTransaction, key)` decodes the stored FLJ1 record to a FlatL JSON value and does not stringify to text. A missing primary key panics with `dblm.getVal.missing_key`. Stored JSON `null` is returned normally.

`dblm.setPathVal` and `dblm.getPathVal` share the same path syntax and mutation rules as `dblm.setPath` and `dblm.getPath`, but path values are FlatL JSON values instead of JSON text. `dblm.getPathVal` panics with `dblm.getPathVal.missing_key` or `dblm.getPathVal.missing_path` when the record or selected path is absent; JSON `null` at an existing path is still a successful read.

The legacy text APIs (`dblm.set`, `dblm.get`, `dblm.setPath`, `dblm.getPath`) are unchanged. `dblm.get` on format 1 still returns canonical JSON text; `dblm.getPath` still returns `null` for missing keys or paths.

#### Informational latency (indexed document, text vs `*Val`)

The figures below are **medians per primary key** from local benchmark scripts (not pass/fail thresholds). Treat each value as **±10%** on the same machine and build. Workload: **500** records, index on `profile.city`, small nested JSON (`profile`, `tags`, `score`), **3** measured rounds, `json.stringify` / `json.parse` where noted. Reproduce with `test/bench/dblm_json_kv_vs_path_indexed.sh` and `test/bench/dblm_json_val_vs_stringify_indexed.sh`.

| Operation | `jsonFormat: 0` | `jsonFormat: 1` (text API) | `jsonFormat: 1` (`*Val`) | `jsonFormat: 1` (app-shaped round-trip) |
|---|---|---|---|---|
| Read one field (`getPath` / `getPathVal`, `$.profile.city`) | ~16 µs/key | ~14 µs/key | ~14 µs/key | — |
| Read full document to text | ~12 µs/key (`get`) | ~15 µs/key (`get`) | — | — |
| Read full document to FlatL JSON | — | — | ~62 µs/key (`getVal` + field checks) | ~73 µs/key (`get` + `json.parse` + field checks) |
| Write one indexed field (`setPath` / `setPathVal`, city change) | ~4.4 ms/key | ~4.4 ms/key | ~4.4 ms/key (similar order) | — |
| Write full document (indexed city change) | ~4.3 ms/key (`set`) | ~4.3 ms/key (`set`) | ~4.3 ms/key (`setVal`) | ~4.3 ms/key (`json.stringify` + `set`) |
| `indexCheck` after writes (single call, amortized) | ~7.5 µs/record | ~2.5 µs/record | same FLJ1 path as text | — |

Reads: `*Val` path reads match text `getPath` cost; **`getVal` materializes a full `FlatValue` tree** and is slower than `get` text on a tiny document, but **`getVal` is still slightly faster than `get` + `json.parse`** when the application needs an object. Writes: **indexed** `set` / `setPath` / `setVal` / `setPathVal` are dominated by LMDB and index maintenance; skipping JSON text on the FlatL side saves only a small fraction (on the order of **±10%**), not orders of magnitude. Use `getPathVal` / `setPathVal` for hot single-field access; use `getVal` / `setVal` to avoid JSON strings in application code, not to beat raw `dblm.get` without parsing.

`dblm.getPath(dbOrTransaction, key, path)` reads a JSON value using the DBLM path syntax. Paths begin with `$` (the complete document), followed by `.property` segments and `[index]` array segments. Quoted property names are accepted after a dot, for example `$."display name"`. Missing keys or paths return `null`. The same public path syntax and behavior apply to `jsonFormat: 0` and `jsonFormat: 1`; the storage-specific parsing and encoding remain internal to DBLM.

`dblm.setPath(dbOrTransaction, key, path, jsonValue)` parses `jsonValue` as a complete JSON value and updates the selected document. `$` replaces the root. A final object property may be created; intermediate properties must already exist. `[index]` replaces an existing array element. `[<]` prepends an element and `[>]` appends an element to an array.

`dblm.delPath(dbOrTransaction, key, path)` deletes an object property or array element. `[index]` deletes the selected array element and compacts the array; `[<]` deletes the first element and `[>]` deletes the last. Deleting `$` is rejected; use `dblm.del()` to delete the complete DBLM record.

These operations do not accept JSON_QUERY expressions or wildcards. `[*]` and the JSON_QUERY array-length syntax remain specific to JSON_QUERY. All path writes use the normal DBLM write path so secondary indexes and unique constraints are maintained with the record update.

`dblm.find()` and filtered `dblm.count()` accept two independent filters: `keyQuery` for the primary key and its Key Tags, and `jsonQuery` for the stored value. The outer combination is always AND:

```flat
 dblm.find(dbOrTransaction, keyQuery, jsonQuery, limit, offset)
 dblm.count(dbOrTransaction, keyQuery, jsonQuery)
```

Both filters are required STRING expressions. `*` is the no-filter expression for either side; `=*` is an equivalent no-key-filter alias. A Key Tags query is evaluated against slash-separated primary-key segments, independently of the stored value:

| `keyQuery` form | Meaning |
|---|---|
| `*` or `=*` | No key filter |
| `=name` | Exact primary-key match |
| `=name/*` | Prefix match for keys beginning with `name/` |
| `=[a..z]` | Inclusive bytewise primary-key range |
| Any other valid expression | Evaluate as a Key Tags expression |

A leading `=` is reserved for selectors. Invalid selector syntax is rejected and is never retried as a Key Tags expression. The selector endpoints are inclusive and retain bytewise ordering and backslash escaping. For compatibility with existing scripts, the former selector spellings `prefix*` and `[a..z]` remain accepted as aliases; new code should use the explicit `=name/*` and `=[a..z]` forms.

### Key Tags with `keyTagMode` / `keyTagsMode` 1

Key Tags are typed metadata derived **only** from primary-key bytes. They are independent of the stored record value and of the native `json.*` JSON_QUERY APIs (there is no `$key` path in JSON_QUERY). With mode **0** (default), Key Tags expressions in `keyQuery` still work: DBLM parses each primary key and evaluates the expression during a primary scan, but no tag postings are maintained and no Key Tags index plan is available. Mode **1** additionally validates keys on write, maintains postings in the same LMDB transaction as the primary record, and—after explicit backfill reaches `READY`—may use postings to narrow candidates. The evaluator for the full Key Tags AST is always authoritative; index plans are an optimization.

Runnable illustrations live under `test/cases/dblm/139_key_query_integration/`, `examples/dblm/27_key_tag_json_cross_intersection.fl`, and related DBLM cases from Stage943 onward; parser/segment unit coverage is in cases **136–138**.

#### Primary-key segment syntax (definitions)

The primary key is a FlatL STRING split into **segments** by `/`. Each segment is exactly one of three forms:

| Segment form | Tag type | Meaning |
|---|---|---|
| `field` | Boolean (presence) | Field `field` is present with Boolean value `true`. |
| `field=integer` | Integer | Signed 64-bit integer tag on `field`. |
| `field:value` | String | UTF-8 string tag on `field`. |

**Field names** are 1–255 bytes, must start with `A`–`Z`, `a`–`z`, or `_`, and may continue with letters, digits, `_`, `.`, or `-`. **Integers** use optional ASCII `-` followed by decimal digits; `+` prefixes, fractions, and exponents are rejected. Leading zeros are allowed (`count=0007` is the integer `7`). Values must fit signed int64 (`-9223372036854775808` … `9223372036854775807`). **String values** follow `:`; they must be valid UTF-8, at most **4096** bytes, and must not contain `:` or `/` (those bytes are reserved as delimiters). Integer and String are distinct types: `location=101` is not the same tag as `location:101`.

Segment order is not semantically significant for indexing; the same distinct tags in different `/` order share the same posting set. Up to **256** distinct tags are stored per key after deduplication. Repeating an identical segment does not create multiple tags. Repeating the same field with **different** Integer or String values creates multiple tags on that field (query predicates match if **any** of those values satisfies the comparison).

**Global key rules** (all modes, including mode 0): the key must be non-empty; it must not contain embedded NUL; it must not contain `*` anywhere (`dblm.key.wildcard_reserved`). Segments must not be empty (`stock/` and `/stock` are invalid).

**Opt-out:** if the first byte is `#`, the key is a normal primary record but **no** Key Tags are parsed or indexed (`#foo/bar` is always an empty tag set). Such keys cannot satisfy a positive Key Tags predicate such as `client exists`; they can still match `field = false` when the Boolean segment is absent (see below).

With **mode 1**, every `dblm.set()` key is validated with the segment parser before the write transaction starts; failures surface as `dblm.key_tag.syntax:<reason>@<byte-offset>` and abort the write. Enabling mode 1 on a non-empty database requires every existing primary key to pass the same parser; legacy keys containing `*` block a successful Key Tags backfill `READY` state. Changing only the stored **value** at an unchanged primary key does not change tags.

#### Key Tags query language (`keyQuery`)

When `keyQuery` does not match a selector row in the table above, it is parsed as a **Key Tags expression** (not JSON). Top-level `*` and `=*` are selector-only aliases; they are invalid inside a Key Tags expression.

**Predicates** (after a field name):

| Form | Applies to | Semantics |
|---|---|---|
| `field exists` | any tag on `field` | True if the key has any Boolean, Integer, or String tag on `field`. |
| `field = true` / `field = false` | Boolean segment only | Equality or inequality against presence of a Boolean segment (not Integer/String tags on the same name). |
| `field = n`, `!=`, `>`, `>=`, `<`, `<=` | Integer tags only | True if **any** Integer tag on `field` satisfies the comparison. `!= n` is true when **no** Integer tag on `field` equals `n`. |
| `field between lo and hi` | Integer tags only | Inclusive bounds; `lo` and `hi` must satisfy `lo <= hi`. True if any Integer tag on `field` lies in the range. |
| `field = "text"` / `field != "text"` | String tags only | Exact UTF-8 match after JSON-style string escapes (`\\`, `\"`, `\n`, `\r`, `\t`). Literal text must not contain `:` or `/`. |

**Combining predicates:** `NOT`, `AND`, and `OR` are recognized case-insensitively. Parentheses group subexpressions. Precedence is `NOT` (unary) tightest, then `AND`, then `OR`—so `a AND b OR c` means `(a AND b) OR c`. Parser/evaluator depth is bounded; oversized expressions fail with a dedicated error.

**Multi-valued fields:** several Integer or String tags on one field behave as a set; range and equality tests succeed if **any** member matches. For `!=` on Integer or String, another unequal value on the same field does **not** make the predicate true; only the absence of an equal tag does.

**`#` opt-out keys:** contribute no tags, so `field exists` and positive String/Integer matches are false; Boolean `field = false` is true (no Boolean segment present). No-filter selectors and scans still include these records.

#### How combined queries run

Execution model for `find()`, filtered `count()`, and `delWhere()`:

1. **Dispatch `keyQuery`:** no-filter (`*` / `=*`), `=…` selector, legacy prefix/range aliases, or Key Tags AST.
2. **Narrow primary keys:** selector paths use exact/prefix/range LMDB seeks. Key Tags paths use a primary scan until postings are `READY`, then—when safe—posting seeks (and optionally the numeric Key Tags B-tree for integer ranges when `numericKeyIndex: 1` is `READY`). The planner may intersect Key Tags candidates with JSON secondary-index candidates under `queryMaxCandidates` / `queryMaxBytes` budgets.
3. **Apply `jsonQuery`:** when `jsonQuery` is `*`, stored values are not parsed. Otherwise JSON_QUERY runs on each remaining candidate (after offset/limit rules for `find()`).
4. **Result:** logical filter is always **`keyQuery AND jsonQuery`**. Each language has its own internal `AND`/`OR`/`NOT`; there is no cross-language OR.

`find()` returns `{key, value}` rows in primary-key byte order after both filters; `offset` skips leading matches and `limit` caps the returned count. Filtered `count()` counts matching primary records once. Unfiltered `dblm.count(db)` is unchanged.

Use `dblm.explainAnalyze(dbOrTransaction, keysSelector, jsonQuery[, keyQuery])` when inspecting mixed Key Tags / JSON plans; the optional fourth argument uses the same Key Tags grammar as `find()`. The legacy `keysSelector` argument remains the older primary-key selector form (`*`, `=prefix/*`, and so on), separate from `keyQuery`.

The `jsonQuery` expression retains the existing JSON_QUERY grammar. A `jsonQuery` of `*` is an identity filter: the query does not parse record values for filtering. This makes key-only scans work with plain-text and binary values. When `jsonQuery` is not `*`, the full JSON_QUERY expression is evaluated after the key filter, so the result is `keyQuery AND jsonQuery`; there is no implicit OR between the two languages. Key Tags and JSON_QUERY retain their own internal Boolean operators and parentheses.

`keyTagMode: 1` adds persistent mode compatibility, validates existing keys when enabling the mode and validates all new keys on `dblm.set()`. It also maintains persistent Key Tags postings transactionally for new/updated keys and deletes. The resumable Key Tags backfill is explicit and bounded: it repairs postings for legacy records, persists its primary-key cursor and counters, and can resume after closing and reopening the environment. Because live writes already maintain postings transactionally, the backfill can safely add postings idempotently without a separate delta journal: inserts are covered by normal writes, deletes remove postings, and updates to a primary key do not change its tags. The final batch atomically stores `READY` with its posting writes.

When Key Tags backfill status is `READY`, `find()`, filtered `count()`, and `delWhere()` can use postings to build bounded primary-key candidate sets. The planner directly supports field existence, Boolean `= true`, Integer comparisons and inclusive `between`, and String equality. When `numericKeyIndex: 1` is configured and its separate numeric backfill is also `READY`, signed-integer range comparisons and inclusive `between` use ordered numeric B-tree seeks instead of enumerating the Key Tags dictionary; integer equality continues to use the collision-checked hash lookup. If the numeric index is disabled or not READY, range predicates use the existing dictionary-posting path. The full Key Tags AST is re-evaluated for every candidate. Stage973 keeps the numeric range seek scratch key in a fixed-size stack buffer bounded by the shared 255-byte Key Tags field limit and pre-encodes the inclusive upper bound once per lookup rather than once per posting. The informational comparison benchmark is `test/bench/dblm_numeric_keytag_range.sh`; it runs the same integer range queries with numeric indexing disabled and enabled, verifies result counts independently, and reports average query time and fetched/evaluated record counts. Benchmark results depend on cardinality, selectivity, and host cache state; numeric indexing remains opt-in. For `AND`, an indexed child may safely narrow candidates even when the other child is unsupported; for `OR`, both branches must have safe candidate plans. `NOT`, Boolean absence/false, and `!=` predicates are still evaluated by the full Key Tags matcher and use a primary scan unless a positive `AND` sibling supplies a safe candidate superset. Every candidate is rechecked against the complete Key Tags expression and the JSON_QUERY expression, so postings are an optimization and never replace query semantics. When both Key Tags and JSON secondary-index candidate programs are available, DBLM materializes them under one LMDB snapshot and intersects their sorted primary-key sets before fetching primary values. The JSON candidate materializer receives only the memory remaining after the Key Tags candidate set. If the combined intersection cannot fit, DBLM retains the smaller safe candidate source when possible; if neither source is available or safe, it uses the correctness-preserving primary scan fallback. If only one source is available, it remains a safe superset and the other predicate is evaluated as a residual.

`find()` returns a LIST of `{key,value}` result objects in primary-key byte order, applying `offset` after both filters and stopping after `limit` matches. `count()` counts matching primary records once. The existing unfiltered `dblm.count(db)` overload remains unchanged.

## Error handling and lifecycle

Invalid handles, invalid argument types, empty keys, and key lengths beyond LMDB's limit produce a `dblm.*` native failure. Errors returned by LMDB populate the generic external-error API with provider `lmdb` and the LMDB result code.

The process-wide environment registry prevents duplicate `mdb_env_open()` calls for the same canonical path across FlatL VMs/tasks. Handles are reference-counted; the underlying environment closes when the final handle is released.

## Build and availability

The module is enabled by default in native and WASM builds and can be omitted with `dblm=0`:

```sh
make dblm=1                 # native, bundled LMDB
make dblm=0                 # native without LMDB
make -f Makefile.wasm dblm=1
make -f Makefile.wasm dblm=0
make fleditor-wasm-dblm-smoke dblm=1 jwt=0 tls=0
make fleditor-wasm-test dblm=1 jwt=0 tls=0
```

The current WASM build compiles the same LMDB implementation. `fleditor-wasm-dblm-smoke` runs a focused headless DBLM regression against the actual Emscripten module in Node.js, covering KV, explicit transactions, secondary indexes, JSON_QUERY wildcard expansion beyond 1,024 values, `find`, bulk deletion, storage statistics, map growth, clear, and reset. `fleditor-wasm-test` includes this DBLM smoke in the broader WASM suite. FLEditor-specific IndexedDB persistence/export for LMDB environment directories is a separate follow-up; this module does not classify LMDB files as SQLite project assets.

## Secondary index definitions

Stage880 added a persistent catalog for opt-in JSON-path index definitions. Stage881 adds explicit materialization with `dblm.indexBuild()` and atomic maintenance of READY indexes by `dblm.set()` and `dblm.del()`. Definitions remain non-queryable until built. Stage883 adds conservative JSON_QUERY equality planning, and Stage884 extends it to intersect multiple READY indexes.

| Function | Signature | Returns | Behavior |
|---|---|---|---|
| `dblm.indexDefine` | `dblm.indexDefine(db, name, jsonPath, unique?)` | BOOL | Persist a new definition. `unique` defaults to `false`; duplicate names are rejected. |
| `dblm.indexDrop` | `dblm.indexDrop(db, name)` | BOOL | Remove a definition; returns `false` if it does not exist. |
| `dblm.indexList` | `dblm.indexList(dbOrTransaction)` | LIST | Return `{name,path,unique,ready}` objects ordered by name from the selected snapshot. |
| `dblm.indexBuild` | `dblm.indexBuild(db, name)` | BOOL | Atomically backfill and publish the named secondary index. A ready index is left unchanged. |
| `dblm.indexRebuild` | `dblm.indexRebuild(db, name)` | BOOL | Synchronously resume or run an online rebuild to completion. |
| `dblm.indexRebuildStart` | `dblm.indexRebuildStart(db, name)` | BOOL | Create a new online rebuild or resume its persisted incomplete state. Repeated calls do not reset progress. |
| `dblm.indexRebuildStep` | `dblm.indexRebuildStep(db, name, batchSize)` | OBJECT | Process at most `batchSize` primary records or rebuild-journal entries and return progress. |
| `dblm.indexRebuildStatus` | `dblm.indexRebuildStatus(dbOrTransaction, name)` | OBJECT | Read-only state/progress query from the selected snapshot; returns READY when no rebuild is pending. |
| `dblm.indexRebuildStop` | `dblm.indexRebuildStop(db, name)` | BOOL | Stop an active rebuild and remove its temporary resources; preserve the active READY index. |
| `dblm.indexRebuildDrop` | `dblm.indexRebuildDrop(db, name)` | BOOL | Discard an incomplete rebuild, including a paused rebuild recovered after restart; preserve the active READY index. |
| `dblm.keyTagRebuildStart` | `dblm.keyTagRebuildStart(db)` | BOOL | Create or resume the persisted Key Tags backfill; does not reset its cursor. Requires `keyTagMode: 1`. |
| `dblm.keyTagRebuildStep` | `dblm.keyTagRebuildStep(db, batchSize)` | OBJECT | Process at most `batchSize` primary-DBI rows and return `{state,processed,total,progress,done}`. |
| `dblm.keyTagRebuildStatus` | `dblm.keyTagRebuildStatus(db)` | OBJECT | Read persisted backfill state; returns `NOT_FOUND`, `BUILDING`, or `READY`. |
| `dblm.numericIndexBuild` | `dblm.numericIndexBuild(db)` | BOOL | Create or resume the persisted numeric Key Tags backfill. Requires `numericKeyIndex: 1`. |
| `dblm.numericIndexBuildStep` | `dblm.numericIndexBuildStep(db, batchSize)` | OBJECT | Process at most `batchSize` primary-DBI rows and return `{state,processed,total,progress,done}`. |
| `dblm.numericIndexBuildStatus` | `dblm.numericIndexBuildStatus(db)` | OBJECT | Read numeric backfill state; returns `NOT_FOUND`, `BUILDING`, or `READY`. |
| `dblm.indexLookup` | `dblm.indexLookup(dbOrTransaction, name, value, limit?, offset?)` | LIST<STRING> | Exact typed-value lookup; returns matching primary keys in bytewise order. |

`indexRebuildStart` requires an existing READY definition. It creates a shadow index and durable source/delta stores, or resumes the incomplete rebuild already recorded for that logical index. Repeated calls are create-or-resume and never reset the saved cursor. `indexRebuildStep` advances bounded work with `batchSize` in the range 1–1,000,000; applications control its cadence. The active READY index remains queryable and normal `set`/`del` operations continue maintaining it while also journaling the latest primary-record state in the same LMDB write transaction. The shadow scan and delta replay are restartable. A unique index uses duplicate-capable shadow postings during construction so a stale duplicate in the scan can be reconciled by later journal entries; uniqueness is checked before publication.

When the shadow is caught up and validated, the catalog is atomically switched to the new physical DBI. Readers using an older LMDB snapshot continue resolving the old physical index; new readers resolve the published index. `indexRebuildStatus` is read-only and can be called with a DB handle or explicit transaction handle; transaction handles report the state visible in that LMDB snapshot. With no pending rebuild, an existing READY index reports `{state: "READY", rebuilding: false, progress: 100}`. A missing logical index reports `NOT_FOUND`; a defined but not-yet-built index returns `dblm.index.not_ready`; a rebuild recovered at environment open reports `PAUSED`. Opening the environment discovers and preserves incomplete work but does not execute batches. `indexRebuildStart` explicitly resumes it.

The rebuild status exposes exact logical journal telemetry; see DBLM test #111 and `examples/dblm/24_rebuild_journal_telemetry.fl` for the latest-value-wins accounting behavior. Configured limits are enforced before active-index or primary-record mutation. If a proposed write/delete would exceed either limit, the operation fails with `dblm.rebuild.journal_limit`; no journal entry is dropped, the active READY index remains unchanged, and the caller may continue using an explicit transaction because the rejected operation has not modified it. Limits apply to each logical index rebuild independently. The journal counters are persisted with rebuild metadata and updated transactionally, so ordinary write checks are O(1) rather than scanning the full journal. Legacy in-progress rebuild metadata is upgraded by calculating its current journal counters in the transaction before its next metadata write.

`indexRebuildStop` removes an active rebuild's temporary stores. `indexRebuildDrop` removes any incomplete rebuild, including one in `PAUSED` state after restart. Both preserve the active READY index and return false when there is no eligible rebuild. `indexRebuild` preserves its synchronous BOOL contract: it creates or resumes an online rebuild and repeatedly advances it to completion. `indexBuild` remains idempotent and does not rebuild an already READY index. Schema operations reject a same-thread active explicit writer with `dblm.index.write_active`.

Key Tags backfill is separate from JSON secondary-index rebuilds. `keyTagRebuildStart` creates the initial persistent cursor or resumes the existing one. `keyTagRebuildStep` accepts a batch size from 1 through 1,000,000; each batch writes postings and advances the saved primary-key cursor in one LMDB transaction. Repeating Start is idempotent. After process/database close, the next Start resumes after the last committed key. Live `set`/`del` and bulk-delete operations continue maintaining postings during backfill, so the scan is an idempotent repair pass and requires no separate delta journal. The `total` field is an estimate captured from the primary DBI entry count (which includes internal descriptors); `processed` counts user primary records visited. `progress` is capped at 99 until the final transaction commits `READY`, then becomes 100. `dblm.reset()` removes the backfill metadata along with postings and tag IDs, so a fresh database can be rebuilt. Stage948 added READY-only Key Tags candidate planning. Stage949 added cost-based selection between Key Tags and JSON secondary-index candidates. Stage950 adds cross-index intersection for `find()`, filtered `count()`, and `delWhere()`, and exposes the combined plan through `explainAnalyze()`. Full predicate evaluation and scan fallback remain authoritative.

The status object contains `state`, `rebuilding`, `processed`, `total`, `progress`, `done`, `journalEntries`, and `journalBytes`. `state` is one of `READY`, `BUILDING`, `PAUSED`, or `NOT_FOUND`. `processed` counts primary records scanned; `total` is the record-count estimate captured at Start; `progress` is an integer percentage capped at 99 until atomic publication, then 100. `done` is true for READY and for a Step result that just completed publication. `journalEntries` is the number of primary keys currently represented in the rebuild delta journal. `journalBytes` is the exact logical encoded footprint of those entries (primary-key bytes plus journal-value bytes); it excludes LMDB page and allocator overhead. Both telemetry fields are zero when no rebuild is pending. Status reads these values from the selected LMDB snapshot. New-format rebuild metadata provides O(1) status reads; legacy in-progress metadata is counted by scanning the delta DB until it is upgraded. Repeated writes to one primary key replace its journal value and do not increase `journalEntries`; a delete is represented by a one-byte tombstone until replay. `Stop` is for an active BUILDING operation; `Drop` also accepts PAUSED work. Both are idempotent and return false when there is nothing eligible to remove.

The catalog supports up to 32 definitions. Names are 1–48 ASCII characters from `[A-Za-z0-9_-]`. Paths are dot-separated property segments using the same character set, with each segment 1–127 characters and a total path length up to 256 characters. The special path `$` selects a scalar JSON root. Empty segments and leading/trailing dots are rejected. The optional `unique` argument must be BOOL.

Definitions are stored in the reserved named DBI `__flat_dblm_index_catalog_v1`, separate from primary records. The catalog format is versioned and validated when listed. `indexBuild` creates a named DBI, backfills it in one write transaction, and publishes its READY state in that same transaction. A unique build fails with `dblm.index.unique` if existing records contain duplicate values across different primary records. READY index entries are updated or removed in the same LMDB transaction as the primary write or delete. String scalar index keys include a one-byte type tag, so their encoded size must fit the actual environment-specific LMDB maximum key size (`mdb_env_get_maxkeysize`). If an indexed string is too long, `dblm.set`, `dblm.indexBuild`, or online rebuild fails with `dblm.index.value_too_long`; the implementation never truncates or silently skips the value, because that would make a READY index incomplete. A failed `set` is rejected before index, rebuild-journal, Key Tags, or primary-record mutation. A failed initial `indexBuild` aborts its transaction and does not publish READY. An online rebuild that encounters such a value remains BUILDING until it is stopped or dropped. Public exact lookup keys and prefix/range lower seek bounds that exceed the same LMDB limit are rejected with `dblm.index.value_too_long`. Internal JSON query planning treats an over-limit equality key as impossible in a READY index and returns an empty candidate stream or uses its safe fallback; it never sends an invalid key to LMDB. Values that fit the environment's actual maximum remain supported; DBLM test #181 verifies a 600-byte indexed string. For a dot-separated property path, JSON objects are traversed and STRING, NUMBER and BOOL scalar leaves are indexed; if the path resolves to a list, each distinct supported scalar element contributes a posting. For the special root path `$`, only a scalar root STRING, NUMBER or BOOL is indexed; root arrays are not expanded into element postings because `$` refers to the complete root value. Valid UTF-8 non-JSON text is treated as a STRING only for the `$` root path. Duplicate values within one record are deduplicated, while unique indexes enforce uniqueness across records. NULL, objects, nested lists, missing paths, invalid UTF-8/binary values and unsupported leaf types produce no posting. NULL remains queryable with `$ is null`, but is not indexed. String, number and boolean values use distinct type tags. Definitions persist across environment close/reopen and are shared by handles for the same environment. The internal LMDB named-DBI descriptor is reserved and hidden from primary KV reads, writes, cursors, scans and counts. Schema operations require a DB handle and use their own write transaction; they reject a nested same-thread explicit writer with `dblm.index.write_active`. `indexList` includes `ready`, distinguishing definitions from materialized indexes; it accepts either a DB handle or an explicit transaction handle and reads that transaction snapshot.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.indexDefine(db, 'by_email', 'profile.email', true)
  dblm.indexDefine(db, 'by_status', 'status')
  dblm.indexBuild(db, 'by_email')
  dblm.indexBuild(db, 'by_status')
  dblm.indexRebuildStart(db, 'by_email')
  io.outln(dblm.indexRebuildStep(db, 'by_email', 1000))
  dblm.indexRebuild(db, 'by_email')
  io.outln(dblm.indexList(db))
  dblm.indexDrop(db, 'by_status')
  dblm.close(db)
  OK
```

`indexLookup` accepts only STRING, NUMBER or BOOL query values; the query type must match the indexed JSON scalar type. `limit` defaults to 1024 and is capped at FlatL's maximum list length; `offset` defaults to zero. Both must be non-negative integers. A zero limit returns an empty list after validating that the index exists and is READY. Missing indexes fail with `dblm.index.not_found`; definitions that have not been built fail with `dblm.index.not_ready`; a READY catalog entry whose named DBI is missing fails closed with `dblm.index.dbi_missing`. A unique index returns at most one primary key; a non-unique index returns all matching primary keys, ordered bytewise. Lookup accepts DB handles and explicit read/write transaction handles and observes their LMDB snapshot, including uncommitted index updates in a write transaction. The returned list contains the original primary-key bytes represented as FlatL STRING values.

```flat
use native dblm
use native list
#main
  db = dblm.open('inventory.lmdb')
  dblm.set(db, 'product/101', '{"sku":"A-100","stock":12}')
  dblm.set(db, 'product/102', '{"sku":"A-100","stock":8}')
  dblm.indexDefine(db, 'by_sku', 'sku')
  dblm.indexBuild(db, 'by_sku')

  products = dblm.indexLookup(db, 'by_sku', 'A-100', 20, 0)
  io.outln(list.len(products))
  io.outln(list.get(products, 0))
  dblm.close(db)
  OK
```

Compound indexes and further online rebuild capabilities remain later work. `dblm.indexLookupPrefix(dbOrTransaction, name, prefix, limit?, offset?)` performs an ordered prefix scan over STRING index values; an empty prefix matches every STRING posting. `dblm.indexLookupRange(dbOrTransaction, name, start, end, limit?, offset?)` performs an inclusive bytewise STRING range scan (`start <= value <= end`). Both return primary keys ordered by encoded index value and then primary key, support multi-value indexes, and use the caller's transaction snapshot. Range endpoints and prefixes must be FlatL STRING values; numeric and BOOL range comparisons are not supported. Prefix lookup seeks directly to the first possible key with LMDB `MDB_SET_RANGE`; range lookup starts at its lower bound and stops after the inclusive upper bound. See `examples/dblm/16_range_prefix_index_lookup.fl` and DBLM test #80. The planner intersects up to eight READY scalar indexes for safe equality predicates and can union two READY scalar indexes for a supported OR expression. A pure AND tree of two or more READY scalar equality indexes is executed by a direct N-way cursor merge (reported by `explainAnalyze()` as `cursor_streaming_intersection` for two inputs or `cursor_streaming_multiway_intersection` for three or more; root strategies are `cursor_merge` and `multiway_cursor_merge`). The merge uses one LMDB cursor per equality posting list and no candidate arrays, so memory is proportional to the number of index inputs. `cursorReads` on each leaf reports posting entries read by that cursor, and `mergeSteps` on the root reports merge iterations. OR trees and other non-pure-intersection plans continue using bounded candidate materialization. Union candidate keys are sorted and deduplicated before full-query evaluation; an unavailable branch index triggers a primary-scan fallback. When multiple indexes are available, it obtains exact equality-key cardinalities with LMDB duplicate counts and starts with the smallest posting list; estimates do not read primary records and share the same transaction snapshot as the subsequent lookups. A unique index naturally estimates to zero or one result. A zero estimate short-circuits the AND query; intersection also stops scanning a posting list once all current candidates have been found. Only primary keys are retained during intersection, packed into a shared byte arena and referenced by offset/length descriptors; JSON values are fetched after reduction in the same snapshot. If an estimate cannot be trusted, planning falls back to the primary scan. All final JSON_QUERY evaluation remains authoritative.

Stage965 documents and enforces the environment-specific LMDB key-size boundary for JSON scalar indexes; see [Stage965 — DBLM JSON Index Long Values](../../plans/stage965-dblm-json-index-long-values.md). Stage966 optimizes skewed Key Tags posting intersections with `MDB_GET_BOTH_RANGE` and borrowed LMDB key views; see [Stage966 — DBLM Posting Intersection Optimization](../../plans/stage966-dblm-posting-intersection-optimization.md). The informational benchmark `test/bench/dblm_adaptive_intersection.sh` compares uniform, dense and highly skewed distributions; set `FLAT_DBLM_BENCH_ROWS` to adjust the dataset size. `test/bench/dblm_intersection_matrix.sh` compares 2/4/8-index queries with short keys and 2/4-index queries with long keys. Stage891 calibrates the sparse/bitmap cost estimate using per-pass membership allocations and candidate-descriptor work; primary-key bytes are excluded because both strategies share the packed key arena. See [Stage891 — DBLM Intersection Cost Model Calibration](../../plans/stage891-dblm-intersection-cost-calibration.md). See [Stage879 — DBLM Secondary Index Contract](../../plans/stage879-dblm-secondary-index-contract.md), [Stage880 — DBLM Persistent Index Catalog](../../plans/stage880-dblm-index-catalog.md), [Stage881 — DBLM Index Materialization](../../plans/stage881-dblm-index-materialization.md), [Stage882 — DBLM Exact Index Lookup](../../plans/stage882-dblm-index-lookup.md) and [Stage883 — DBLM JSON_QUERY Index Planner](../../plans/stage883-dblm-json-query-index-planner.md), [Stage884 — DBLM Multi-Index Intersection](../../plans/stage884-dblm-multi-index-intersection.md), [Stage885 — DBLM Selectivity-Aware Index Planning](../../plans/stage885-dblm-selectivity-aware-planner.md), [Stage886 — DBLM Adaptive Intersection & Early Termination](../../plans/stage886-dblm-adaptive-intersection.md), and [Stage887 — DBLM Merge-Based Intersection](../../plans/stage887-dblm-merge-intersection.md), and [Stage888 — DBLM Packed Candidate Arena](../../plans/stage888-dblm-packed-candidate-arena.md), [Stage894 — DBLM structured query planner explanation](../../plans/stage894-dblm-query-planner-explain-api.md), and [Stage895 — DBLM secondary-index integrity check](../../plans/stage895-dblm-index-integrity-check.md), and [Stage890 — DBLM Adaptive Intersection Strategy](../../plans/stage890-dblm-adaptive-intersection-strategy.md), [Stage901 — DBLM Range and Prefix Index Lookup](../../plans/stage901-dblm-range-prefix-index-lookup.md), and [Stage902 — DBLM Index Union Planning](../../plans/stage902-dblm-index-union-planning.md). FLEditor IndexedDB persistence/export remains separate follow-up work.

### Optional intersection telemetry

For diagnostic builds, DBLM can report the internal multi-index JSON_QUERY intersection strategy without adding a FlatL API or changing stored data. Build Native with:

```sh
make rebuild-native dblm_trace=1
```

Set `FLAT_DBLM_TRACE=1` when running the program to enable the output; each multi-index query then writes one `DBLM-INTERSECTION` line to standard error. Without this runtime variable, a telemetry-enabled build remains quiet (so normal test harnesses are unaffected). The fields report the number of selected indexes, initial/final candidate counts, intersection passes, inline/sparse/heap-bitmap pass counts, peak estimated temporary bytes for candidate descriptors/key arena/membership storage, and whether the planner fell back to a primary scan. The counters are compiled out by default; `dblm_trace=0` is the normal build.

The same compile-time option is accepted by the WASM Makefile (`dblm_trace=1`), where diagnostics are routed through the Emscripten standard-error stream. This is diagnostic output only, not a stable application API.

To validate a Native diagnostic build against the intersection benchmark matrix:

```sh
sh test/bench/dblm_intersection_telemetry.sh .
```

### JSON_QUERY planner explain diagnostics

For diagnostic builds, compile DBLM planner instrumentation with
`make rebuild dblm_trace=1`. Set `FLAT_DBLM_EXPLAIN=1` when running the program
to print `DBLM-EXPLAIN` records to stderr. These explain records describe safe
equality hints, matching READY indexes, selected index order and posting
cardinality estimates, each intersection pass and its membership strategy,
and primary-scan fallback reasons. The existing `FLAT_DBLM_TRACE=1` summary
remains independently available. Both are opt-in; normal builds and normal
runs remain quiet. Explain output is diagnostic only and does not change query
results or the JSON_QUERY evaluator's authority.

Runnable example: `examples/dblm/11_query_planner_explain.fl`.

### Structured query planner explanation

`dblm.explain(dbOrTransaction, keysSelector, query)` returns a structured
object describing the physical candidate plan without executing the query or
scanning primary records. In addition to the compatibility summary fields, it
returns:

- `operations`: the linear execution program. Each item has `op`, `slot`,
  `left`, `right`, `index`, `path`, and `estimate`. Operations are emitted in
  dependency order. `index_scan` creates a candidate set in its output slot;
  `union` and `intersection` consume the two referenced input slots and write
  their result to the output slot. Leaf operations use `left = right = -1`.
- `estimatedCount`: estimated cardinality of the final candidate set, or `-1`
  when no usable indexed plan could be built.

The `plan` field retains the existing summary names (`primary_scan`,
`single_index`, `multi_index_intersection`, and `multi_index_union`) and uses
`linear_index_plan` when a more complex nested boolean tree is represented by
the linear program. `reason` gives the selection reason. `indexes` remains the
compatibility list of selected index hints.

Planning recursively lowers supported AND/OR trees, but execution is
iterative over the resulting slot list. An AND can retain one indexed child as
a safe superset when the other child has no usable index; an OR requires safe
candidate plans for both children. NOT and unsupported predicates remain
residual conditions. For `jsonFormat: 1`, a complete plan whose equality leaves
cover the entire predicate is marked exact: execution can trust the matching
postings and skip a redundant FLJ1 JSON_QUERY evaluation. A partial AND plan,
an OR branch with residual conditions, and every format-0 plan retain full
predicate verification. Exact count/delete plans also avoid fetching the
primary values; `find()` still fetches values needed for its public results.

Each equality `index_scan` obtains its exact posting cardinality from the same
LMDB read snapshot. Composite cardinalities are estimates: for `AND`, the
planner uses the independence estimate `left * right / totalRecords`; for
`OR`, it uses `left + right - left * right / totalRecords`, clamped to valid
set-size bounds. These are cost estimates, not correctness assumptions or
persisted statistics. `estimatedCount` can therefore differ from the actual
number of matches when predicates are correlated. The planner only reads the
total record count when the plan contains a composite operation.

`dblm.find()` and filtered `dblm.count()` use the same recursive lowering and
linear operations. Candidate sets are bounded to 262,144 keys; an unavailable
estimate, allocation failure, or cap overflow safely falls back to the primary
scan. `COUNT` and `QUERY` retain their existing selector, pagination, explicit
transaction snapshot, and full JSON_QUERY verification semantics. The function
accepts DB and explicit transaction handles, so posting cardinalities and
record totals use the caller's snapshot when supplied.

Example: `examples/dblm/12_query_planner_explain_api.fl`. The union planner is demonstrated in `examples/dblm/17_index_union_planner.fl`; `dblm.explain()` reports `multi_index_union` for a supported indexed OR expression.

### EXPLAIN ANALYZE

`dblm.explainAnalyze(dbOrTransaction, keysSelector, query[, keyQuery])` executes the query
once and returns one JSON object. The optional fourth argument is a Key Tags
expression using the same grammar as `find()` and filtered `count()`. When it is present and both Key Tags backfill and a JSON secondary index are
usable, the analyzer reports a mixed plan. Positive Key Tags predicates
joined only by AND use `mixed_index_streaming_intersection`; other supported
Key Tags expressions use `mixed_index_intersection`. The single
`cross_index_intersection` operation reports the resulting candidate
cardinality, while the compatibility `indexes` list identifies both source
families. Both sources are read from
the same LMDB snapshot. If only one source is available, the Stage949
single-source cost comparison remains available; if neither source can safely
narrow candidates, execution uses the primary scan. The complete Key Tags and
JSON predicates are still evaluated against fetched primary records.

It never returns matching records or keys;
`dblm.find()` and filtered `dblm.count()` remain the APIs for query results.
The object keeps the planner summary fields and adds `rootSlot`, `actualCount`,
and `execution` measurements. `actualCount` is the number of records that
passed the complete Key Tags and JSON_QUERY predicates.

Every item in `operations` has the same `op`, `slot`, `left`, `right`, `index`,
`path`, and `estimate` fields as `dblm.explain()`, plus `actualCount`. For an
`index_scan`, this is the number of posting keys materialized; for `union` and
`intersection`, it is the number of distinct candidate keys produced in that
slot. The `left` and `right` fields identify the input slots, and `slot`
identifies the output. `rootSlot` identifies the final candidate slot, or `-1`
when no indexed plan is available.

The `execution` object contains `elapsedUs`, `recordsFetched`,
`recordsEvaluated`, `recordsMatched`, and `fallback`. `recordsFetched` counts
primary records fetched for candidate verification (or records visited by a
primary scan); `recordsEvaluated` counts calls to the full JSON_QUERY evaluator;
`recordsMatched` is the final match count. `fallback` is true only when an
indexed candidate program was abandoned and execution continued with a primary
scan. A primary scan selected normally is not reported as a fallback.
The top-level `keyTags` object reports the Key Tags candidate path independently of the JSON planner: `strategy` is `numeric_btree_range`, `keytag_dictionary_scan`, `keytag_posting_plan`, `keytag_posting_stream`, `primary_scan`, or `not_applicable`; `numericIndexUsed` is true only when the ordered numeric DBI actually supplied candidates; `numericIndexState` is `READY`, `BUILDING`, `PAUSED`, `NOT_FOUND`, `DISABLED`, `MIXED`, or `NOT_APPLICABLE`. `postingsRead` counts posting entries visited by the selected Key Tags path, including bounded range-cardinality probes when the multi-range JSON-cursor planner compares candidate drivers; `candidatesBefore` is the posting count before primary-key deduplication (or the stream input count for a streaming cross-index path), and `candidatesAfter` is the unique candidate count after Key Tags planning (or after the cross-index intersection when a combined plan is selected), and `temporaryBytes` reports the peak temporary candidate-buffer bytes retained by the Key Tags/cross-index executor (zero for plans that do not materialize such a buffer). For a positive Key Tags AND expression containing one or more integer range/BETWEEN atoms, a direct Key Tags/JSON cursor intersection uses the READY numeric B-tree as its candidate source. With multiple positive numeric ranges, the planner compares their posting cardinalities in the same LMDB snapshot, stopping each count as soon as it exceeds the best candidate count found so far (initially bounded by the candidate budget). The smallest measured range drives the bounded candidate scan; ties retain the earlier atom. A single range skips this estimation pass. The complete Key Tags AST is re-evaluated for each candidate, so all additional numeric ranges and other AND atoms remain exact filters. Since the numeric DBI orders by value rather than primary key, this path sorts and deduplicates its bounded primary-key candidates before probing the READY JSON equality cursors. The callback re-evaluates the complete Key Tags AST for every candidate, so the additional AND atoms remain exact filters. If the numeric index is unavailable or the bounded numeric candidate buffer overflows, the executor retains the established multi-atom dictionary-posting stream. Multiple numeric range atoms do not require multiple value-ordered posting buffers: the most selective measured positive range supplies a safe candidate superset, and the AST callback checks every remaining range. This avoids materializing and intersecting several independently value-ordered posting streams. `postingsRead` includes both the bounded range-estimation reads and the selected range's materialization reads, making the selection overhead visible in diagnostics. If the selected range exceeds the candidate budget, the executor falls back to the established dictionary-posting stream. A bounded-buffer overflow is reported as `numeric_range_candidate_budget`. When a numeric range falls back to the dictionary path, `fallbackReason` identifies `numeric_index_disabled`, `numeric_index_not_built`, `numeric_index_building`, or `numeric_index_paused`; otherwise it explains why the numeric range path was not selected or reports `none`. These counters are collected during the same execution and snapshot; the analyzer does not execute the query a second time.

The operation-level `actualCount` values describe candidate-set sizes, not
final query matches; residual predicates may reduce the final `actualCount`.
When only the Key Tags source is selected, `operations` contains one
`key_tag_posting_scan` item. When both sources are intersected, it contains one
`cross_index_intersection` item and `indexes` contains `key_tags` and
`json_secondary_indexes` source entries with their respective candidate
cardinalities. Stage951 adds a `strategy` field to every operation item:
`sorted_merge` identifies the linear merge used for similarly sized candidate
sets, while `sparse_binary_probe` identifies the in-place binary-search
intersection selected when one set is at least eight times larger than the
other. Stage952 adds a streaming Key Tags path for positive indexable atoms
joined only by AND. It materializes the bounded JSON candidate set once, then
walks matching Key Tags posting cursors and probes those keys against the JSON
set with a bounded bitmap. Multiple Key Tags AND atoms are applied one at a
time, compacting the same candidate array after each posting scan. This avoids
materializing a second Key Tags candidate set and a third intersection result.
The streaming path reports `strategy = "streaming_posting_probe"` and adds
`postingKeysRead`, `candidatesBefore`, `candidatesAfter`, and `temporaryBytes`
to the operation. The `indexes` entry for Key Tags reports `estimateKnown = false`
because its full posting cardinality is intentionally not enumerated; the
JSON candidate count remains known. The posting cursor stops as soon as all
current candidates have been marked, including across multiple matching tag
IDs. Stage956 adds a direct cursor path for a standalone positive Key Tags atom
that can match multiple canonical tag IDs (`field exists`, Boolean true,
positive Integer comparisons, inclusive Integer `between`, or String exact
equality). It merges the sorted posting streams with a bounded min-heap,
deduplicates primary keys, and probes each unique key against READY JSON
equality-index cursors using `MDB_GET_BOTH`. The merge is bounded to 256 tag
streams; exceeding that bound uses the existing safe fallback. The operation
continues to report `strategy = "keytag_json_cursor_probe"`; `postingKeysRead`
counts consumed tag postings, `candidatesBefore` counts unique Key Tags keys
before JSON filtering, `candidatesAfter` counts survivors, `indexProbes`
counts JSON membership checks, and `temporaryBytes` is zero. Boolean false,
`!=`, NOT, OR roots, and unsupported JSON plans retain the existing bounded
materialization and scan fallback strategies. Stage957 first extended this path to selected compound Key Tags AND expressions
using one positive atom as a candidate seed and rechecking the complete AST.
Stage958 replaces that seed path for complete positive AND trees with a true
N-way cursor intersection: each Key Tags atom owns a heap of its matching
canonical-tag posting cursors, each heap emits a sorted deduplicated union,
and leapfrog advancement emits only primary keys present in every atom group.
The resulting keys are probed against every READY JSON equality-index cursor
in the same LMDB snapshot. Same-field predicates such as
`stock >= 20 AND stock <= 30` are supported, including keys with multiple
values for that field. The operation retains
`strategy = "keytag_json_cursor_probe"`; `postingKeysRead` counts posting
entries consumed across all groups, `candidatesBefore` counts unique keys
emitted by the Key Tags intersection before JSON probes, `candidatesAfter`
counts survivors, `indexProbes` counts JSON membership checks, and
`temporaryBytes` remains zero. The implementation is bounded to 32 atoms and
256 total matching tag streams; overflow and unsupported expressions use the
existing safe fallback. OR, NOT, Boolean false, `!=`, and non-positive or
unsupported leaves are not eligible. The complete Key Tags AST is still
rechecked before collection, and final JSON predicate verification remains
authoritative. All paths preserve primary-key order. Stage966 adds leapfrog
range seeking to each posting stream in a lagging atom group: the executor uses
LMDB `MDB_GET_BOTH_RANGE` to jump directly to the current maximum candidate
instead of consuming every intervening duplicate with `MDB_NEXT_DUP`. It then
rebuilds that atom's bounded min-heap and continues the sorted intersection.
The candidate key is borrowed from the active read transaction's LMDB page
rather than copied into a per-candidate allocation; it is consumed before that
posting group advances again. These changes do not alter the DBI layout,
posting encoding, query semantics, or public API. The informational benchmark
`test/bench/dblm_keytag_posting_seek.sh` creates a deliberately skewed
distribution and reports both elapsed query time and `postingKeysRead`, making
the number of traversed postings visible. Runnable examples:
`examples/dblm/26_key_tag_cost_explain.fl` and
`examples/dblm/27_key_tag_json_cross_intersection.fl`. An
operation not reached because execution fell back reports `-1` for `actualCount`.
The API measures the query execution path and does not execute the query a
second time to gather statistics. For a DB handle, it holds one read snapshot
through planning and execution; an explicit transaction uses the caller’s
snapshot. Example: `examples/dblm/20_query_planner_explain_analyze.fl`.

### Numeric Key Tags index backfill and maintenance

`numericIndexBuild()` creates or resumes the numeric index's persistent `NIB1` backfill record. `numericIndexBuildStep(db, batchSize)` accepts batches from 1 through 1,000,000; each batch writes numeric postings and advances the saved primary-key cursor in one LMDB transaction. Repeating Build is idempotent and does not reset progress. After close/reopen, Build resumes after the last committed primary key. While the index is BUILD_REQUIRED or BUILDING, live `set` and delete operations maintain numeric postings in the same transaction as the primary record; this makes the backfill an idempotent repair pass and avoids a separate delta journal. The final batch writes `numericIndexState = READY` and READY backfill metadata in the same commit as its postings. `numericIndexBuildStatus()` is read-only. `clear()` removes numeric postings while preserving READY, so later writes continue maintaining the empty READY index. `reset()` drops/recreates the numeric DBI, removes backfill metadata, and restores BUILD_REQUIRED. Integer posting keys consist of the UTF-8 field name, a zero separator, and an 8-byte big-endian signed-order encoding; duplicate values are primary keys. The signed-order transform flips the int64 sign bit, so lexicographic DBI order matches numeric order across `INT64_MIN` through `INT64_MAX`. After Stage972, the query planner uses this DBI for signed-integer `>`, `>=`, `<`, `<=`, and inclusive `between` Key Tags predicates once the numeric backfill is READY. Equality remains on the Key Tags hash lookup; disabled or not-READY numeric indexes fall back to the dictionary path. Numeric range candidates are deduplicated and rechecked against the complete Key Tags AST and JSON_QUERY. This index is exclusively for primary-key Key Tags; JSON secondary indexes retain their own storage and lookup paths. Cases #194–196 verify resumable backfill, write/delete and explicit-transaction abort atomicity, clear/reset lifecycle, ordered range planning, signed boundaries, multi-value deduplication, and mixed JSON-index intersection. Stage974 extends `explainAnalyze()` with a top-level `keyTags` diagnostic object that identifies the actual range strategy, numeric-index state, whether the numeric B-tree was used, posting entries read, candidates before/after deduplication, and the reason for dictionary fallback. Case #198 verifies READY numeric-B-tree use for inclusive BETWEEN and strict greater-than, NOT_FOUND/BUILDING/disabled dictionary fallbacks, and READY multi-atom AND plus JSON cursor intersection. Case #200 exercises multi-atom BETWEEN and strict-greater paths with an additional integer equality atom, multi-valued primary-key deduplication, JSON equality cursor membership, and BUILDING fallback. These cases check posting and candidate counts against their fixtures.

### Secondary-index integrity check

`dblm.indexCheck(dbOrTransaction, name)` validates one READY secondary index without modifying it. It runs both sides of the comparison in one LMDB snapshot: it scans primary records and verifies that every supported scalar has its exact typed posting, then scans the index and verifies that every posting points to an existing primary record whose current JSON value still produces that indexed key. Invalid JSON and missing/unsupported paths are consistently treated as non-indexed values, matching index build and write maintenance.

The returned object contains `valid`, `checkedRecords`, `expectedEntries`, `actualEntries`, `missingEntries`, and `orphanEntries`. `missingEntries` counts expected postings absent from the index. `orphanEntries` counts stored postings whose primary record is missing or whose current indexed value no longer matches the posting. A mismatched posting can therefore contribute to both counters: the expected posting is missing and the stale posting is orphaned. `valid` is true only when both error counters are zero and expected/actual entry totals agree. The operation is read-only and accepts DB handles and explicit read/write transaction handles, including uncommitted changes visible in that transaction. The cost is proportional to the primary records plus index entries; it is intended for diagnostics/maintenance, not the hot query path. Missing definitions fail with `dblm.index.not_found`, unbuilt definitions with `dblm.index.not_ready`, and missing READY DBIs with `dblm.index.dbi_missing`. No repair is attempted.

For environments opened with `jsonFormat: 1`, secondary-index extraction uses validated FLJ1 zero-copy views instead of decoding every stored record into a `FlatValue` tree. The same extractor is used by live `set()`/delete maintenance, initial index builds, online rebuild source scans, and both sides of `indexCheck()`. Multi-value paths, scalar type tags, duplicate suppression, root-scalar behavior, LMDB key-size checks, and unique-index enforcement retain the established index contract. The stored index catalog and posting-key representation are unchanged, and index plus primary-record mutations remain atomic in the same LMDB transaction. Format 0 continues to use the text JSON parser. See [DBLM secondary indexes over FLJ1](../FLJ1_JSON_SECONDARY_INDEXES.md) and DBLM case #224.

```flat
use native dblm
#main
  db = dblm.open('inventory.lmdb')
  dblm.indexDefine(db, 'by_email', 'profile.email', true)
  dblm.indexBuild(db, 'by_email')
  report = dblm.indexCheck(db, 'by_email')
  if report.valid
    io.outln('index is consistent')
  else
    io.outln(report)
  end
  dblm.close(db)
  OK
```

See `examples/dblm/13_index_integrity_check.fl` and DBLM test #72.

### End-to-end practical workflow

`examples/dblm/21_practical_workflow.fl` is a runnable Native workflow with the
shared `products.jsonl` fixture. It resets its dedicated demo environment at
the start so the example is deterministic, imports the JSONL records, defines
and builds READY indexes, runs a nested AND/OR query, saves the complete
`explainAnalyze()` object to `query-analysis.jsonl`, and demonstrates
`delWhere()`, `delPrefixKeys()`, `clear()`, and `reset()`.

Run the Native sample from the repository root after building `flc` and `flvm`:

```sh
make flc flvm
bin/flc -o bin/dblm-practical.fb examples/dblm/21_practical_workflow.fl
bin/flvm bin/dblm-practical.fb
```

The same source and fixture are mirrored under
`docs/fleditor_site/examples/dblm/` for FLEditor. Build the browser runtime with
`make -f Makefile.wasm dblm=1`. DBLM itself uses the same LMDB implementation
in WASM, but FLEditor does not currently persist/export LMDB environment
directories as IndexedDB project assets. The LMDB directory in this example is
therefore runtime filesystem data; only the JSONL fixture and generated report
are ordinary project MEMFS files.

### Informational performance benchmarks

The DBLM performance cases are registered with `bin/run_tests` under
`test/cases/perf/`. Cases 34–36 cover adaptive intersection, the intersection
cost matrix, and cost-based planner versus primary scan. Stage933 adds cases
37–38 for 100K/500K record scale (batched inserts, READY-index build/rebuild,
indexed updates, timed `find`/`count`, and storage footprint), case 39 for 1M
record batched inserts and storage footprint, and case 40 for indexed `delWhere`
plus streaming `delPrefixKeys`. Stage979 adds case #202 under
`test/cases/dblm/` with `categ = "perf"`: a Native/FLEditor-WASM strategy
matrix covering primary scans, JSON indexes, Key Tags hash/dictionary/posting
paths, numeric B-tree ranges, JSON/Key Tags cursor intersections, dictionary
fallback, and candidate-budget fallback. It reports per-query median/P95
samples, separate index-build times, `explainAnalyze()` planner counters, and
temporary candidate-buffer bytes. `make test-perf` runs the Native perf cases;
`make test-dblm-perf-cross-platform` builds and runs the same generated FlatL
sources on Native and FLEditor WASM, then compares stable result/strategy
metrics. `FLAT_DBLM_PERF_ROWS` can scale case #202 from 2K to 1M rows; the
regular perf-category default is intentionally smaller. Run an individual
case with, for example, `bin/run_tests perf 37`; timings are informational and
correctness checks are enforced independently of elapsed time. See
`test/bench/README.md` for workload controls and resource requirements.
