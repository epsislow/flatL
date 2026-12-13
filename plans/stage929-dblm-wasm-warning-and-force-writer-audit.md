# Stage929 — DBLM WASM wait-path warnings and cross-thread force audit

## Scope

- Remove the three Emscripten single-thread build warnings in `flat_dblm_runtime.c` without changing the Native wait path.
- Audit whether `dblm.mapGrow(..., force)` can safely abort a write transaction owned by another OS thread.
- Do not add storage-stat fields; `dblm.storageStats()` already exposes map capacity, file length, page extent, reader metadata, and primary-DB page/entry counters.
- Cross-process map resize/adoption remains explicitly out of scope.

## WASM warning cleanup

The Emscripten non-pthread build excludes the blocking `mode == wait` implementation and returns `dblm.mapGrow.wait.unsupported`. The monotonic clock helper and its local timing/wait variables were nevertheless compiled, producing unused-function/unused-variable warnings.

Guard `dblm_monotonic_ms()`, `started_ms`, and `wait_rc` with the same condition as the supported blocking wait implementation: `!__EMSCRIPTEN__ || __EMSCRIPTEN_PTHREADS__`. The Emscripten pthread build uses `clock_gettime(CLOCK_MONOTONIC)` for elapsed-time accounting instead of returning a constant zero. The non-pthread WASM build does not compile the helper or the wait-only locals.

## Cross-thread write transaction force audit

### Existing contract

- DBLM records both `owner_task_id` and `owner_thread` for each explicit transaction.
- Normal transaction operations require both the owning task and the creating OS thread.
- `dblm.mapGrow(..., force)` closes cursors and aborts process-local transactions only after a process-wide DBLM native-operation gate and a preflight scan.
- Before any destructive invalidation, force rejects a foreign-thread write transaction with `dblm.mapGrow.force.thread_busy`. Regression #128 proves that the foreign writer remains usable and can commit; a later force succeeds after that commit.
- DBLM opens environments with `MDB_NOTLS`. LMDB's own `lmdb.h` documents that `MDB_NOTLS` ties reader slots to transaction objects and allows a synchronized read-only transaction to span threads. It does not remove write-transaction thread ownership; the same documentation says write transactions must be serialized in an OS thread.

### Finding

The process-wide native-operation gate proves that no DBLM native call is currently executing, but it does not transfer ownership of an already-open LMDB write transaction. Calling `mdb_txn_abort()` from the force caller while the transaction belongs to another OS thread is not a supported ownership transfer and must not be introduced.

A cooperative owner-thread abort request could set a pending cancellation flag and let the owner abort at its next DBLM safe point. This is not a guaranteed `force`: an owner may be idle, blocked outside DBLM, or never make another DBLM call. It therefore cannot promise prompt completion and cannot safely be used to remap the environment while the transaction remains active.

Scheduler cancellation alone is not sufficient unless the runtime can guarantee that transaction teardown executes on the exact OS thread that created the LMDB write transaction. The current DBLM API/runtime contract does not provide such a pinned owner-thread cleanup executor.

A dedicated writer actor/thread could make ownership explicit by routing all write-transaction operations and finalization through one pinned OS thread. That would be a larger architectural change affecting transaction execution, ordering, error propagation, and shutdown; it is not a local enhancement to `mapGrow(force)`.

### Decision

Keep the current safe rejection `dblm.mapGrow.force.thread_busy`. Do not abort a foreign-thread write transaction, use asynchronous thread cancellation/signals, or claim that a cooperative request is a guaranteed force operation. Revisit only as a separate writer-ownership architecture proposal. Cross-thread read-only cleanup remains supported under the existing `MDB_NOTLS` synchronization rules.

## Validation

- Native Clang rebuild with DBLM enabled.
- Compile-only Emscripten single-thread macro probe to ensure the three unused warnings are gone; compile-only pthread macro probe to ensure the timed wait branch remains syntactically valid. These probes are not a substitute for an actual `emcc` build.
- DBLM regressions #124–130, including #128 foreign-thread writer rejection and owner-thread commit recovery.
- Documentation generation and generated JavaScript syntax check.
