# 144 — Runtime-owned Resource Locks (`sync.rl*`)

## Status

Stage 543 implementation checkpoint. Resource Locks are implemented in the
native runtime and validated through `sync#003`. Stage 544 — task-ID WaitGroup (`wg`) is implemented in Archive 547; see Plan 145.

## Public API

```text
sync.rlCreate() -> resourceLockId
sync.rlLock(resourceLockId, namespace, keys)
sync.rlTryLock(resourceLockId, namespace, keys)
sync.rlUnlock(resourceLockId, namespace, keys)
sync.rlIsLocked(resourceLockId, namespace, key)
sync.rlHasLock(resourceLockId, namespace, key)
sync.rlClose(resourceLockId)
```

A resource is identified by `(namespace, key)`. Namespace is a non-empty
string; keys are a non-empty LIST of finite numeric or non-empty string scalar
identifiers. String namespace/key values are limited to 255 bytes and reject
embedded NUL. Key type is preserved (`101` differs from `'101'`). Duplicate
keys in one request are rejected. Input order does not affect set identity.

## Runtime model

- Handles are opaque positive numeric IDs owned by one `FlatRuntime`. They
  share the runtime's monotonically increasing Sync-handle ID sequence with
  Mutex handles, avoiding cross-family ID collisions.
- Handles are transferable through direct numeric `task.spawn()` arguments.
  The creator and tasks that receive/use the handle retain runtime references.
  Close requires the caller to hold a reference and rejects other live users,
  owners, or waiters.
- Ownership belongs to FlatL Task IDs, never native worker IDs.
- Each request is copied into runtime-owned key records before entering the
  scheduler registry; VM-local string/list storage is not retained.
- `rlLock` acquires all requested keys atomically or none. Contention queues
  the complete request and suspends the task cooperatively.
- `rlTryLock` has identical atomicity but never waits. It returns false for an
  owned conflict or an earlier overlapping waiter.
- `rlUnlock` validates the complete key subset before releasing anything;
  partial unlock is supported, but a non-owner or mixed owned/unowned list is
  rejected without partial release.
- Duplicate keys are rejected, and number/string key types remain distinct.

## Fairness and scheduling

Waiters are ordered FIFO for overlapping resource sets. A later request may
pass an earlier blocked request only when the two requests are disjoint. This
prevents barging and starvation for a contested key without freezing unrelated
work. When resources are released, the runtime scans queued requests and
atomically grants every currently satisfiable request that has no earlier
overlapping waiter. Granted key ownership is published before waking the task;
the VM retries the original native instruction and consumes its handoff marker.

The wait graph records every current owner dependency for a multi-key wait,
not only the first owner, and checks all of them for cycles. A contended wait
while the task owns a Channel transaction is rejected. Worker threads are not
blocked while a FlatL task waits.

## Lifecycle and failure

- Cancelling a waiter removes its complete queued request.
- Task terminal cleanup removes waiters and releases every key owned by that
  task, then services newly satisfiable waiters.
- Resource Locks do not become POISONED after owner failure: the runtime does
  not know whether application data protected by a key is consistent.
- `rlClose` never forcibly releases another task's resources. It succeeds only
  when the handle has no owned keys, no waiters and no other live references.
- `rlIsLocked(handle, namespace, key)` is an instantaneous read-only snapshot
  indicating whether any task currently owns one resource. `rlHasLock` reports
  whether the calling task owns it. Neither operation reserves or waits; callers
  must use `rlTryLock`/`rlLock` for synchronization correctness.
- PANIC diagnostics distinguish invalid handle, namespace, key list/key,
  duplicate key, recursive lock, non-owner unlock, busy/referenced close,
  deadlock and Channel-transaction wait rejection.
- Registry scope is one runtime; cross-process/distributed locks are out of
  scope. Timed acquisition is deferred.

## Tests

`sync#003` covers:

- Atomic overlapping multi-key acquisition and no partial ownership.
- Conflict-aware FIFO: a later try-lock cannot barge onto a key requested by
  an earlier waiter.
- Progress of disjoint requests while an overlapping request is blocked.
- Namespace isolation and numeric-versus-string key identity.
- Partial unlock while retaining other keys.
- All-or-nothing try-lock failure and duplicate-key rejection.
- Non-owner unlock and close rejection while another task retains a handle.
- Owner FAIL cleanup, waiter cancellation and owner cancellation handoff.
- Wait-cycle detection across incremental multi-key acquisitions.
- Eight contending tasks with four native worker threads.
- One-shot runtime cleanup and compilation/execution of the FLEditor example.
- `rlIsLocked`/`rlHasLock` snapshots before acquisition, during ownership from
  the owner and a non-owner, and after release.
- Exact PANIC identifiers for non-owner unlock, duplicate keys, recursive
  acquisition, deadlock, busy close, close with another live reference, and
  waiting while holding a Channel transaction.

Run:

```bash
bin/run_tests 'sync[3]' -v -e
```

Focused regression:

```bash
bin/run_tests 'sync[1-3]' -v -e
bin/run_tests 'flvm[22-29,39-44,101]' -v -e
bin/run_tests 'sync[1-3]' -v -e
```

## Validation — Archive 544

- `make -j2`: PASS.
- `make docs`: PASS, 83 documentation sections generated.
- `sync#003`: PASS, including cooperative and four-worker runtime modes,
  cancellation tests, one-shot cleanup and FLEditor example execution; five
  additional consecutive runner invocations PASS (5/5).
- `sync#001-003`: PASS; broader focused regression
  `flvm[22-29,39-44,101]` and `sync[1-3]` PASS (18/18 combined).
- ASan/UBSan and TSAN: not yet run for this checkpoint.
- Actual Emscripten/WASM rebuild and browser execution: not run; `emcc` is not
  available in this environment.


## API extension — Archive 545

- Added `sync.rlIsLocked` and `sync.rlHasLock` as non-blocking, read-only
  ownership snapshots.
- Added distinct Resource Lock PANIC identifiers for invalid handle/namespace,
  malformed keys and duplicate keys, recursive acquisition, non-owner unlock,
  busy/referenced close, deadlock and Channel-transaction wait rejection.
- `sync#003` now checks both probe semantics and exact PANIC diagnostics.
- Validation: `make -j2` PASS; `sync[3]` PASS; `sync[1-3]` PASS.
