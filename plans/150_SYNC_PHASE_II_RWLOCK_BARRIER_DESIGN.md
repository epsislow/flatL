# 150 — Sync Phase II: Read/Write Lock and Barrier design

## Status

Approved design baseline. Phase II RWLock implementation and its final
API/lifecycle audit are complete through Archive 566. Archives 554–561 added
the runtime-owned RWLock registry, public API, scheduler-aware FIFO contention,
reader-batch handoff, owner-terminal cleanup/poisoning, cancellation cleanup
and wait-cycle detection. Archive 562 added deterministic reader-batch
coverage; Archive 563 added non-head multi-reader wait-graph coverage; Archive
564 added worker-pool stress and ASan/UBSan/TSan validation; Archive 565 added
the `__EMSCRIPTEN__` single-thread/no-pthreads shim check. Archive 566 fixed
RWLock task-handle retention for direct `task.spawn()` arguments, closed
reference-cleanup gaps on task-creation failure paths, aligned `rwState()`
invalid-handle diagnostics with the rest of the API, and documented the full
public surface. The complete `sync` suite passes 18/18, including cooperative
and native worker-pool RWLock tests.

The host-compiler Emscripten shim is not an actual `emcc` WASM build or browser
run; `emcc` is unavailable in the current environment. An earlier Archive 565
run exposed an intermittent pre-existing Resource Lock deadlock-test failure,
but the complete suite subsequently passed 18/18 in Archive 566. Keep actual
Emscripten/browser verification as a portability follow-up when the toolchain
is available. RWLock is complete and Barrier implementation may proceed.

This plan is based on the Phase I implementation and the current runtime model
recorded in Plans 140–149. The user confirmed successful FLEditor/WASM browser runs
for both `resource_lock.fl` and `sync_lifecycle.fl`; the `sync` suite passes
9/9, and the focused `sync[3]` and `flvm[178]` tests pass from the earlier Phase I
checkpoint.

## 1. Goals and boundaries

Phase II adds two coordination primitives to the existing runtime-owned,
scheduler-aware `sync` module:

- `rw`: a task-owned Read/Write Lock for shared read access and exclusive write
  access.
- `br`: a reusable rendezvous Barrier for a fixed cohort of known task IDs.

Both primitives must preserve the Phase I execution contract:

- Handles are opaque numeric IDs scoped to one `FlatRuntime`.
- Ownership and participation are associated with FlatL task IDs, never worker
  thread IDs.
- Contended operations suspend FlatL tasks through the scheduler. They must
  never block a native worker thread.
- Native worker-pool and cooperative/WASM execution have the same public
  semantics.
- Waiter publication and wakeup use the existing scheduler/ready-queue path.
- Waiting while holding an open Channel transaction is rejected.
- Cancellation, FAIL, PANIC, task destruction and runtime teardown leave no
  leaked owners, waiters or registry references.
- Existing Mutex, Named Lock, Resource Lock, WaitGroup, Once, Atomic and Channel
  semantics remain unchanged.

This phase does not add cross-process synchronization, timed waits, dynamic
barrier membership, lock upgrade/downgrade, or OS-thread blocking waits.

## 2. Read/Write Lock (`rw`)

### 2.1 Proposed public API

```text
sync.rwCreate() -> rwLockId
sync.rwReadLock(rwLockId)
sync.rwTryReadLock(rwLockId) -> BOOL
sync.rwReadUnlock(rwLockId)
sync.rwWriteLock(rwLockId)
sync.rwTryWriteLock(rwLockId) -> BOOL
sync.rwWriteUnlock(rwLockId)
sync.rwState(rwLockId) -> STRING
sync.rwRecover(rwLockId)
sync.rwClose(rwLockId)
```

The `Try` operations are non-waiting and must obey the same fairness rules as
blocking acquisition: they return `false` rather than bypassing an earlier
conflicting waiter.

### 2.2 Ownership model

- Multiple distinct tasks may own a read lock concurrently.
- Exactly one task may own the write lock, and no reader may coexist with it.
- A task may not recursively acquire the same RWLock, whether as reader or
  writer. A task holding a read lock cannot acquire a write lock.
- Upgrade and downgrade are unsupported in the initial API. Callers must
  release the read lock and then request the write lock, accepting the normal
  scheduling gap.
- Unlock is valid only for the matching current-task ownership mode.
- The handle is runtime-owned and transferable to child tasks using the
  existing task argument-copy/reference model.

### 2.3 Fairness and queue policy

Use one FIFO waiter queue with reader batching at the queue head:

- If the lock is idle and the queue is empty, a reader or writer may acquire
  immediately.
- If readers are active, new readers may join only when there is no queued
  writer or earlier conflicting waiter.
- When the lock becomes available, a writer at the queue head is granted alone.
- When one or more readers are at the queue head, grant the contiguous reader
  batch together, stopping before the first writer.
- A writer at the head prevents later readers from bypassing it.

This policy prevents indefinite writer starvation while preserving useful
reader concurrency. It is intentionally not strict one-at-a-time FIFO for
readers: adjacent readers at the head are one grant batch.

### 2.4 Writer failure and poison recovery

A task terminating while it still owns a read lock releases that read
ownership automatically and does not poison the lock, regardless of terminal
result (`OK`, `FAIL`, `PANIC` or cancellation). A task terminating while it
still owns a write lock without `rwWriteUnlock()` poisons the RWLock regardless
of terminal result, including `OK`, because the runtime cannot infer whether
protected data is consistent.

Proposed states:

- `UNLOCKED`: no owner and no poison.
- `READERS`: one or more read owners.
- `WRITER`: one write owner.
- `POISONED`: no owner; a prior writer terminated without a normal unlock.
- `RECOVERING`: an exclusive writer owner has explicitly accepted recovery.

While poisoned, new readers are rejected. A writer may acquire exclusive
recovery ownership, inspect `rwState()`, call `rwRecover()` after repairing
protected data, then call `rwWriteUnlock()` to clear poison. If the recovery
owner terminates before normal unlock, the lock remains poisoned. The exact
PANIC identifiers will be fixed before implementation and documented with the
other `sync.rw.*` diagnostics.

### 2.5 Wait graph and lifecycle

- A reader blocked by a writer depends on that writer task.
- A writer blocked by active readers/writer depends on all current owners.
- FIFO queue predecessors that prevent a try/read/write grant must be included
  in the dependency model where they are the actual blocker.
- Cycle detection must not confuse a valid adjacent-reader batch with a cycle.
- Owner cancellation/terminal cleanup removes read ownership; writer terminal
  cleanup poisons and releases exclusive ownership, then wakes eligible
  waiters.
- `rwClose()` is rejected while any owner, waiter or other live task reference
  can still use the handle. Runtime teardown releases the registry.
- A contended lock operation while holding a Channel transaction is rejected.

## 3. Barrier (`br`)

### 3.1 Participant model decision

Use an explicit fixed cohort of task IDs rather than only a numeric
`participantCount`:

```text
sync.brCreate(participantTaskIds) -> barrierId
sync.brWait(barrierId) -> BOOL
sync.brState(barrierId) -> STRING
sync.brClose(barrierId)
```

The participant list is a non-empty LIST of unique, currently live task IDs in
the same runtime. A minimum of two participants is recommended for the first
version. This makes participant identity explicit and lets runtime terminal
cleanup detect a participant that fails or is cancelled before reaching the
rendezvous. A count-only API cannot reliably distinguish a missing participant
from a task that has not yet arrived.

The barrier handle can be passed to registered tasks and observers. The
creator may be one of the participants or an external coordinator. Only
registered participants may call `brWait()`. Any task may call the read-only
`brState()` and `brGen()` probes.

### 3.2 Generation semantics

- The barrier is reusable across generations while every registered
  participant remains live.
- Each registered task may arrive once per generation.
- A generation completes when every registered participant has arrived.
- Completion advances the generation and wakes all waiters through the
  scheduler ready queue. `brWait()` returns `true` for a completed generation.
- A task not in the registered cohort cannot call `brWait()` (it fails with
`sync.br.not-participant`). It may still call `brState()` and `brGen()`.
- The barrier does not create, start, join or cancel participants; task
  lifecycle remains owned by the Task module.

### 3.3 Broken-barrier semantics

If a registered participant reaches a terminal state before a generation has
completed, the barrier becomes permanently `BROKEN`:

- All tasks waiting in the current generation are woken.
- Their `brWait()` returns `false`; they can inspect `brState()` for `BROKEN`.
- Future `brWait()` calls return `false` immediately.
- No reset or participant replacement API exists. Close the broken handle
  and create a new barrier with a new live cohort.
- A participant that terminates after one completed generation still makes the
  barrier unusable for later generations; this is required because the cohort
  is fixed for the lifetime of the handle.

This is deliberately distinct from WaitGroup behavior. WaitGroup observes a
set of tasks until all become terminal; Barrier requires all members to reach
each rendezvous generation while still participating.

### 3.4 Wait graph, cancellation and close

A Barrier has no single owner, and pairwise task-to-task wait edges would form
an intentional cycle when all participants wait at the same rendezvous. The
implementation must therefore represent the rendezvous as a barrier/group wait
node (or an equivalent hyper-edge) rather than naïvely adding every participant
as the owner of every other participant. The design must still detect external
cycles where a participant cannot reach the barrier because it is waiting on a
resource held by another participant.

Cancellation of a waiting participant breaks the barrier and wakes the other
waiters. A registered participant that fails, panics or is cancelled before
arrival also breaks it through task terminal cleanup. Waiting while holding an
open Channel transaction is rejected.

`brClose()` is rejected while a generation has active waiters or while another
live task retains a usable reference. A broken barrier with no remaining
waiters/references can be closed. Runtime teardown releases all barrier state.

### 3.5 Initial exclusions

- No timeout or timed wait.
- No dynamic register/unregister, arrive-and-drop or participant replacement.
- No `brReset()` API and no reuse after BROKEN; close and create a new handle.
- No implicit task spawning or task ownership transfer.
- No OS-thread barrier primitive in the native module.

## 4. Acceptance matrix

### RWLock

1. Uncontended read lock/unlock and write lock/unlock.
2. Multiple concurrent readers in cooperative mode.
3. Reader blocked by an active writer; writer blocked by active readers.
4. FIFO writer fairness: later readers cannot bypass a queued writer.
5. Contiguous reader batch after a writer releases.
6. `rwTryReadLock` and `rwTryWriteLock` never wait or bypass queued blockers.
7. Recursive/mode-mismatched unlock rejection; upgrade/downgrade rejection.
8. Non-owner unlock and close-while-owned/waited/referenced diagnostics.
9. Reader cancellation cleanup and writer cancellation poison/recovery.
10. FAIL/PANIC cleanup, wait-cycle detection and Channel transaction guard.
11. Native worker-pool contention with exact owner/mutual-exclusion assertions.
12. Direct runtime teardown and handle-reference cleanup.
13. Cooperative Emscripten single-thread behavior without pthread linkage.

### Barrier

1. Invalid/duplicate/terminal/foreign-runtime participant validation.
2. All participants arrive; all wake once; generation advances.
3. Repeated generations with the same fixed cohort.
4. Nonparticipant wait and duplicate/invalid usage diagnostics.
5. Participant fails or is cancelled before arrival: barrier becomes BROKEN.
6. Participant is cancelled while waiting: all other waiters wake with `false`.
7. Future waits after BROKEN return `false`; close/recreate works.
8. Wait-graph behavior for legitimate rendezvous and external dependency cycles.
9. Channel transaction guard and close-while-waited/referenced diagnostics.
10. Native worker-pool rendezvous and cooperative scheduler rendezvous.
11. Runtime teardown with active and broken barriers.
12. Cooperative Emscripten single-thread behavior without pthread linkage.

All tests must use the existing `bin/run_tests` framework. Tests must use
explicit synchronization/test hooks rather than timing sleeps for race claims.

## 5. Implementation order

1. [x] Finalize and approve the public API and the Barrier participant model.
2. [x] Implement and validate RWLock independently. Acquisition/handoff,
   poison/recovery, cancellation, two-writer and multi-reader wait-cycle
   detection, deterministic reader-batch handoff, worker-pool stress,
   ASan/UBSan/TSan, no-pthreads shim, handle references and final API/lifecycle
   audit are complete. A real emcc/browser run remains a toolchain-dependent
   portability follow-up.
3. [ ] Implement Barrier independently, including its barrier/group wait-graph
   representation before exposing `brWait()`.
4. [ ] Add a mixed `rw` + `br` integration/stress test and sanitizer coverage.
5. [ ] Update native docs, source examples, FLEditor examples, generated docs,
   roadmap, implementation status and this plan after each implementation step.

No Phase II code should be merged until its focused tests and lifecycle checks
pass. The Barrier wait-graph representation is a design gate, not an optional
optimization.

## 6. Approved design decisions

The user-approved decisions in this plan are:

- FIFO RWLock queue with contiguous reader batching and writer anti-starvation.
- No read-to-write upgrade or write-to-read downgrade in v1.
- Poison on abnormal writer termination, with explicit exclusive recovery.
- Barrier created from an explicit fixed list of task IDs, reusable by generation.
- A participant terminal event permanently breaks the Barrier; waiters receive
  `false`; no reset or dynamic membership in v1.
- Barrier-specific group wait-graph node/hyper-edge to avoid false cycles.
- `sync.brGen(barrier)` and `sync.brState(barrier)` are read-only probes;
  successful generations advance automatically, while a BROKEN barrier is
  permanent and has no `brReset()` operation.

These decisions are the implementation baseline; do not reopen them without a concrete correctness issue.


## 5. Implementation progress — Archive 554 and API-surface step

Archive 554:
- Added runtime-owned RWLock records for writer ownership, reader ownership,
  poison/recovery state, a unified FIFO waiter queue, and task-handle references.
- Added task record slots for a pending RWLock wait and scheduler handoff.
- Added runtime-destruction cleanup for all RWLock reader records, waiters and
  handle references.

API-surface step:
- Added native IDs, metadata/signatures and dispatch entries for all ten
  `sync.rw*` operations.
- Added native module entry points and task-bridge callback contracts for
  create, read/write lock, try-lock, unlock, state, recover and close.
- The C build succeeds with the expanded native registry.
- The runtime bridge is not yet wired to these callbacks, so the public names
  are registered but calls cannot yet acquire or manage a live RWLock. This is
  an intermediate implementation step, not an exposed/usable feature release.

Next: implement runtime callbacks and scheduler-aware lock state transitions,
then add focused cooperative tests before worker-pool, cancellation, poison,
and teardown coverage. Do not start Barrier until RWLock is operational and
validated.


## 7. Implementation progress — Archive 558

- Fixed RWLock task-reference lifetime by removing a terminating task from each
  RWLock user list on completion, failure, cancellation and explicit destruction.
  This prevents completed child tasks from keeping `rwClose()` busy forever.
- Added `sync[10]`, executed in cooperative and native worker-pool modes. It covers
  concurrent readers, FIFO writer precedence over a later reader, successful
  TryReadLock, busy TryWriteLock, and close after child users finish.
- Validation: `make -j2`, `bin/run_tests 'sync[10]' -v -e`,
  `bin/run_tests sync -v -e` (10/10), and `make docs` all pass.
- Still required before declaring RWLock complete: explicit writer-abandonment
  poison/recover tests, owner cancellation, multi-reader wait-graph coverage,
  queued waiter cancellation, deterministic FIFO/batch tests and worker-pool
  stress/sanitizer runs. Barrier remains blocked on these checks.

## Archive 560 — RWLock cancellation validation

- Added `sync#011` and `test-runtime-rwlock-cancel`.
- Case A cancels a writer while it is queued behind a read owner. The waiter
  must be removed so the owner can release and close the RWLock cleanly.
- Case B cancels an active read owner while a writer is queued. The read owner
  must be cleaned up and the queued writer must receive exclusive handoff and
  allow the root task to close the lock.
- Both cases run through the native worker-pool scheduler and use runtime task
  state/cancellation APIs to synchronize the test; no timing-only assertion is
  used to decide whether cancellation succeeded.
- Remaining validation: cycles involving multiple readers in the wait graph,
  deterministic reader-batch ordering, stress and sanitizers. Barrier remains
  deferred until RWLock is fully validated.


## Archive 561 — RWLock wait-graph cycle validation

- Added `sync#012` and `test-runtime-rwlock-deadlock`.
- Two child tasks acquire separate RWLocks in opposite order, then request the
  other task's lock. The wait graph rejects one request with
  `sync.rw.deadlock`; automatic owner cleanup releases its first lock and lets
  the surviving writer complete.
- The harness runs the scenario in both cooperative scheduling and the native
  worker pool, checks that exactly one child completes and the other fails with
  the expected PANIC diagnostic, and verifies that the root closes both locks.
- Focused validation: `make -j2`, `sync[12]`, the complete `sync` suite and
  `make docs` pass. This covers a two-writer cycle; cycles where one writer
  depends on multiple simultaneous readers, deterministic reader batching and
  sanitizer stress remain open. Barrier remains deferred.


## Archive 562 — RWLock deterministic reader-batch validation

- Added `sync#013` and `test-runtime-rwlock-reader-batch`. The scenario holds a
  read lock while a writer queues, then queues two readers behind that writer.
  After the original reader releases, the first granted reader increments a
  shared Atomic and waits until the second reader has also entered while still
  holding its read lock. The test can complete only if the contiguous reader
  batch is granted together; granting only the first reader would strand it.
- The focused case runs in cooperative and native worker-pool modes and checks
  the exact two-reader arrival count.
- Validation for this step: `make -j2` PASS; `sync[13]` PASS; ten consecutive
  invocations of `sync[13]` PASS (each invocation runs cooperative and
  worker-pool modes); complete `sync` suite 13/13 PASS; `make docs` PASS
  (84 sections). ASan/UBSan/TSan were not completed in this step.
- Still open before Phase II completion: a deterministic multi-reader wait-graph
  cycle through a non-head reader, repeated worker-pool ownership/handoff/cleanup
  stress, and ASan/UBSan/TSan coverage. Barrier remains deferred.


## Archive 563 — Multi-reader wait-graph validation

- Added `sync#014` and `test-runtime-rwlock-multi-reader-deadlock`.
- The scenario establishes two active readers on one RWLock. The reader that
  is deliberately the non-head entry in the runtime reader list waits for a
  second RWLock held by a writer. That writer then requests exclusive access
  to the shared RWLock. Correct cycle detection must inspect the head reader
  (which does not lead to a cycle) and continue to the non-head reader, whose
  wait edge closes the cycle.
- The writer must fail with the exact `sync.rw.deadlock` PANIC; both readers
  must complete after automatic cleanup releases the writer's gate ownership.
- The harness runs in cooperative and native worker-pool modes.
- Validation: `make -j2` PASS; focused `sync[14]` PASS; 25 consecutive focused
  harness invocations PASS (both execution modes each time); full `sync` suite
  14/14 PASS. Documentation was updated. ASan/UBSan/TSan and broader worker-pool
  stress remain open; Barrier remains deferred.


## Archive 564 — RWLock worker-pool stress and sanitizer validation

- Added `sync#015` and `test-runtime-rwlock-stress`. Twelve reader tasks and one
  writer contend for the same RWLock. An Atomic counter verifies that every
  participant completed its critical section exactly once. The harness repeats
  ten fresh runtime executions in cooperative mode and ten in native worker-pool
  mode, checking task completion, lock close, Channel destruction and successful
  direct runtime teardown.
- The stress test exposed a cross-primitive wakeup bug: generic task-completion
  handling traversed `waiting_on` edges without excluding RWLock waiters. Since
  RWLock uses `waiting_on` as its first wait-graph edge, a completed blocker
  could incorrectly wake a still-queued RWLock waiter. The generic
  `runtime_wake_waiters_locked()` path now excludes tasks with
  `waiting_rw_lock != NULL`; RWLock handoff remains the only normal wake path
  for these waiters.
- Repeated normal validation: ten invocations of the stress harness passed;
  each invocation executes ten rounds in both scheduler modes (100 rounds per
  mode total, 2,600 critical-section operations).
- Sanitizers: focused stress harness built with ASan+UBSan and leak detection
  enabled — PASS; TSan build and execution — PASS, no race report.
- Full `sync` suite, `make -j2` and `make docs` are recorded for this archive.
  Actual Emscripten/no-pthreads RWLock execution and final RWLock audit remain
  before Phase II RWLock can be marked complete. Barrier implementation remains
  deferred.


## Archive 566 — RWLock final API and lifecycle audit

- Fixed direct `task.spawn()` handle retention for RWLocks. Numeric RWLock IDs
  passed as child arguments now register the child as a user immediately, not
  only when it first calls an RWLock operation. The reference is released on
  completion, failure, cancellation and explicit task destruction.
- The new `sync#017` proves that a child which has not yet used its passed
  RWLock still prevents the creator from closing it; the child subsequently
  acquires/releases the lock and completes. Both cooperative and native
  worker-pool modes pass.
- Closed-handle `rwState()` now reports the common `sync.rw.handle.invalid`
  diagnostic instead of the generic `sync.rwState.failed`. `sync#018` verifies
  the exact PANIC in cooperative and native worker-pool modes.
- Fixed task-creation rollback paths so mutex, Resource Lock and RWLock task
  references are released if later task publication fails.
- Added the complete `sync.rw*` API, ownership, fairness, poison/recovery,
  handle-reference and diagnostic documentation to `doc_src/natives/sync.md`;
  updated test indexes, generated docs, Plan 150, roadmap and implementation
  status.
- Validation: `make -j2` PASS; `sync[10-18]` 9/9 PASS; complete `sync` suite
  18/18 PASS; `make docs` PASS (84 sections). The full FLVM suite was not run.
- RWLock is complete. Barrier (`sync.br`) is the next Phase II implementation
  step. A real emcc/browser build remains deferred until the toolchain is
  available; the no-pthreads host shim passes.
