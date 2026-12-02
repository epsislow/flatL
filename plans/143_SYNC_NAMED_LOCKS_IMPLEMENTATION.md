# 143 — Runtime-wide Named Locks implementation

## Status

Stage 542 implementation checkpoint. `sync.nl*` is implemented and covered by
`flvm#177`. Stage 543 Resource Locks (`rl`) is implemented in Archive 544 and
documented in Plan 144. Stage 544 WaitGroup (`wg`) is next. This plan records
the implemented contract and validation for Archive 543.

## Public API

```text
sync.nlLock(name)
sync.nlTryLock(name)
sync.nlUnlock(name)
```

There is no explicit create or close operation. The name is the lookup key.
The first acquisition creates the runtime registry entry; an entry is removed
when it has no owner and no waiters.

## Name contract

- Name must be a non-empty FlatL string of at most 255 bytes.
- Names are compared exactly and case-sensitively, byte-for-byte.
- Embedded NUL bytes are rejected so C-string registry keys cannot alias.
- `cache:rebuild` and `Cache:rebuild` are different locks.
- Registry scope is one `FlatRuntime`; it is shared by every task VM and
  native worker in that runtime, but not across runtimes/processes/machines.
- No timeout argument is part of the initial API. Timed acquisition is
  deferred until a separate scheduler-deadline contract is designed.

## Ownership and scheduling

- Ownership is a FlatL Task ID, never an OS worker-thread ID.
- `nlLock` acquires immediately when free. If another task owns the name, the
  caller is appended to the FIFO waiter queue and transitions to `WAITING`.
- The task records a wait-graph edge to the current owner. Existing cycle
  detection rejects a request that would create a wait cycle.
- A contended wait while the caller owns a Channel transaction is rejected;
  the scheduler must not suspend a task while it holds a Channel transaction.
- The native call requests retry/yield. The VM retries the same native
  instruction after wakeup; the operation completes only after ownership is
  handed directly to the waiter.
- `nlUnlock` assigns ownership to the oldest valid waiter while holding
  `scheduler_mutex`, before waking it. New callers cannot barge ahead.
- `nlTryLock` never queues or suspends. It returns `true` when acquired and
  `false` when another task owns the name.
- Named Locks are non-reentrant. Recursive acquisition and non-owner unlock
  are errors.

## Lifetime and failure behavior

- There is no user-visible lock handle and no reference-counting protocol for
  numeric IDs; the registry entry is retained by its owner/waiter state.
- Cancelling a waiter removes only that waiter's queue node. It does not
  disturb the current owner or remaining FIFO order.
- If an owner completes, fails, panics or is cancelled while holding a name,
  terminal cleanup releases ownership and hands it to the next valid waiter.
- Named Locks do not become POISONED. They are advisory coordination names and
  the runtime cannot infer whether application data protected by a name is
  consistent after owner failure. The application must make interrupted work
  safe to retry.
- When the last owner/waiter leaves, the registry entry is reclaimed.
- Runtime teardown frees any remaining registry entries after task cleanup.

## Tests

`flvm#177` covers:

- Cooperative same-name contention and FIFO handoff.
- `nlTryLock` returning false while another task owns the name.
- Independent names progressing without interfering with one another.
- Non-owner unlock rejection and non-reentrant acquisition rejection.
- Waiting while holding a Channel transaction is rejected.
- Owner FAIL cleanup and owner CANCEL cleanup with waiter handoff.
- Waiter cancellation removes the queued waiter and leaves the owner usable.
- Wait-cycle detection for two tasks acquiring two names in opposite order.
- Eight contending tasks incrementing shared Channel state under one name,
  both cooperatively and with four native worker threads.
- One-shot runtime teardown of an acquired-but-not-explicitly-unlocked name.
- Compilation and execution of the FLEditor `named_lock.fl` example.

Run:

```bash
bin/run_tests 'flvm[177]' -v -e
```

## Validation — Archive 543

- `make rebuild -j2`: PASS (full native rebuild; FLEditor WASM skipped because
  Emscripten is unavailable).
- `make docs`: PASS, 83 documentation sections generated.
- `bin/run_tests 'flvm[177]' -v -e`: PASS 1/1.
- `flvm#177` repeated 30 consecutive runner invocations: PASS 30/30.
- Focused regression selection
  `bin/run_tests 'flvm[22-29,39-44,101,176-177]' -v -e`: PASS 17/17.
- `flvm#177` compiles and executes the FLEditor example in the native one-shot
  runtime. Actual Emscripten/WASM rebuild and browser execution remain open.
- ASan/UBSan and TSAN were not run for this checkpoint; no sanitizer pass is
  claimed.

## Boundaries

- No cross-process/distributed locking.
- No timed `nlLock` in the initial API.
- No recursive ownership.
- No poison/recovery state.
- Resource Locks (`rl`) remain Stage 543 and are not implemented here.
