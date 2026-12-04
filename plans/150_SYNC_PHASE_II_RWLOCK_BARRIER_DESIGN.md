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
is available. RWLock is complete and Barrier implementation may proceed. Archive 570 adds
an isolated internal Barrier state-machine component; it is not yet connected
to scheduler waits or the public native API.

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
live task retains a usable reference. Each cohort participant retains a handle
reference from creation until its terminal state; a task receiving a Barrier ID
as a `task.spawn()` argument also retains a reference, and API use registers an
observer. Terminal cleanup and spawn rollback release those references. A
broken barrier with no remaining waiters and no other live references can be
closed. Runtime teardown releases all barrier state.

#### 3.4.1 Required group-node graph model

The wait graph is a directed bipartite graph containing task vertices and one
barrier-generation vertex `G(barrierId, generation)` for each active rendezvous.
It must not encode a barrier as pairwise task-to-task edges.

For one generation, the graph edges are:

- Every participant that has arrived and is parked in `brWait()` has an edge
  from its task vertex to `G`. This records that the arrived task cannot make
  progress until the group rendezvous completes.
- `G` has an edge to each registered participant that has **not** arrived in
  this generation. Those are the only arrivals still required for completion.
- An unarrived participant keeps its ordinary outgoing wait dependencies
  (single-owner or multi-resource edges) if it is blocked elsewhere.
- Once a participant arrives, it is removed from the group's outstanding
  participant set. Once all have arrived, the generation completes atomically:
  remove `G` and all its incident edges, advance the generation, and wake all
  parked participants.
- A BROKEN barrier removes its active generation node and wakes all parked
  participants with `false`; it must not leave graph edges behind.

This produces the intended distinction: when every participant has arrived,
`G` has no outgoing edges and the generation completes rather than appearing
as a cycle. If participant P has not arrived and is waiting on a resource held
by arrived participant A, the path `G -> P -> ... -> A -> G` is a real
external cycle and must be detected. The same graph shape also exposes cycles
through non-participant resource owners without inventing task-to-task edges
between barrier peers.

The detector must traverse task and group vertices with a visited set keyed by
(vertex kind, stable identity). Allocation failure must reject the new wait
conservatively, consistent with the existing wait-graph policy. A generation
vertex is scoped to one barrier and one generation; it must never be reused in
a way that lets stale edges refer to a later generation.

#### 3.4.2 Graph acceptance cases

1. Two- and three-participant normal rendezvous: no deadlock is reported; all
   waiters wake `true` and generation increments exactly once.
2. A participant not yet arrived is blocked on a mutex held by an arrived
   participant: detect the real cycle and break/wake consistently.
3. An unarrived participant is blocked through a multi-owner Resource Lock;
   traversal must include every blocker, not only the first.
4. A participant waits on an unrelated task/resource chain that eventually
   reaches an arrived participant: detect the external cycle.
5. All participants arrive: the group node is retired before cycle analysis
   can mistake the successful rendezvous for a deadlock.
6. Participant cancellation/failure while waiting: break once, retire graph
   state, and wake all other arrived participants with `false`.
7. Reuse across generations: no old generation edge may affect the next one.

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


## Archive 567 — Barrier group wait-graph design gate

- Refined Plan 150's group/hyper-edge requirement into an explicit directed
  bipartite graph: task vertices plus a generation-scoped barrier vertex.
- Arrived participants point to the generation vertex; the generation vertex
  points only to participants that have not arrived. This avoids the false
  peer-to-peer cycle of a naïve all-to-all representation while preserving
  detection of real external cycles through resources held by arrived peers.
- Defined graph retirement on successful completion and BROKEN transition,
  stable vertex identity, allocation-failure behavior, and seven deterministic
  graph acceptance cases.
- This archive is a design/architecture checkpoint only: no public `sync.br*`
  API or runtime barrier implementation is claimed yet. The implementation must
  begin by generalizing wait-graph traversal to typed task/group vertices and
  proving these graph cases before exposing `brWait()`.


## Archive 568 — Typed wait-graph foundation

- Added `flat_wait_graph.h/.c`, an internal directed graph with typed vertices
  (`TASK` and `BARRIER_GENERATION`) and deduplicated directed edges.
- Added cycle probing as reachability from the proposed edge target back to its
  source. Missing vertices/invalid input and allocation failures are surfaced;
  the runtime conservatively rejects a wait if graph construction fails.
- Replaced the previous task-ID-only DFS in `runtime_wait_would_cycle()` with
  graph construction from current task wait records and typed-vertex traversal.
  Existing Mutex, Named Lock, Resource Lock and RWLock dependency edges retain
  their task-to-task semantics. Barrier-generation vertices are supported by
  the graph primitive but are not yet published by a Barrier runtime object.
- Added `sync#019` with seven deterministic cases: direct and indirect task
  cycles, multi-owner fan-out, typed ID separation, normal group rendezvous
  without false peer cycles, a real cycle through an arrived participant, and
  generation isolation.
- Validation: `make -j2` PASS; `sync#019` PASS; `sync[16-19]` 4/4 PASS; full
  `sync` suite 19/19 PASS; total suite time 30.6 seconds. `make docs` is run
  for this archive. Full FLVM suite not run. No public `sync.br*` API exists yet.
- Next: represent live barrier-generation vertices from runtime Barrier state,
  add generation arrival/removal transitions, then expose `brCreate/brWait`.


## Archive 570 — Barrier generation state machine

- Added `flat_runtime_barrier.h/.c`, an internal fixed-cohort state machine
  with copied unique participant IDs, per-participant arrival generation,
  stable generation-vertex identity, reusable generation advancement, and
  permanent BROKEN state.
- A participant retry after a generation advance consumes its prior arrival
  exactly once and receives the completed generation result; it may then enter
  the next generation on a subsequent call. The final arriver returns
  immediately and is not made to consume the same completion twice.
- Added terminal-participant break entry point and explicit rejection of
  non-participants, duplicate cohorts, invalid generation IDs, and generation
  overflow. The caller must serialize access and supply globally unique live
  generation-vertex IDs.
- Added `sync#020` with nine deterministic state-machine checks, including preservation of an already-completed generation result if the barrier becomes BROKEN before parked waiters resume.
- Validation: `make -j2` PASS; `sync[19-20]` 2/2 PASS; full `sync` suite
  20/20 PASS (30.8s); `make docs` PASS (84 sections). Full FLVM suite and
  sanitizers were not run for this checkpoint.
- Scope boundary: this is the internal state machine only. It is not yet part
  of `FlatRuntime`'s registry, does not park/wake scheduler tasks, does not
  create live wait-graph generation edges, and exposes no public `sync.br*`
  native operations. Next: integrate registry, generation graph edges, task
  terminal/cancellation break handling, then `brCreate`/`brWait`.


## Archive 571 — initial public Barrier scheduler integration

- Added runtime-owned Barrier registry entries backed by the isolated
  `FlatRuntimeBarrier` generation state machine. Barrier handles and generation
  vertex IDs use the shared runtime-local synchronization ID sequence.
- Added `sync.brCreate(participantTaskIds)` and `sync.brWait(barrierId)` native
  operations. Creation copies/validates the fixed cohort and requires all
  participants to exist and be non-terminal. `brWait` parks the calling task
  in the scheduler and retries the same native instruction after wakeup.
- The final arrival advances the generation and wakes all parked participants
  through the ready queue. A parked participant consumes its completed
  generation result exactly once before it can enter the next generation.
- Added live Barrier-generation edges to wait-graph construction. Arrived
  participants point to the generation; the generation points to participants
  that have not arrived. A proposed arrival is checked for a real cycle while
  excluding its own not-yet-arrived edge.
- Participant terminal completion/failure/cancellation permanently breaks
  every active Barrier cohort containing that task and wakes parked waiters.
  Completed-generation results are preserved by the state machine if a later
  participant terminal event breaks the next generation.
- Added `sync#021`, exercising two generations through public `brCreate` and
  `brWait` in cooperative and native worker-pool modes. It checks all four
  waiter results are `true`.
- Validation: `make -j2` PASS; `sync#021` PASS; full `sync` suite 21/21 PASS
  (30.5s). `make docs` and ZIP integrity are run for this archive. Full FLVM
  suite and sanitizers are not run.
- Scope boundary: `brGen`, `brState`, and `brClose` are not yet exposed. Further
  work must add observer probes, explicit lifecycle/close policy, focused
  BROKEN/cancellation/deadlock tests, and sanitizer stress.


## Archive 572 — Barrier probes and close (2026-12-04)

- Exposed `sync.brGen(barrierId)` and `sync.brState(barrierId)` as read-only
  probes available to participants and non-participant observers. Generation
  is zero-based; state returns `ACTIVE` or `BROKEN`.
- Exposed `sync.brClose(barrierId)`. The initial implementation is
  conservative: only a permanently BROKEN barrier with no remaining parked
  waiters can be closed. An ACTIVE barrier returns
  `sync.br.close-busy`, because its fixed live cohort may still hold usable
  handles. This is safe but stricter than a future per-task handle-reference
  implementation could be. Runtime teardown continues to reclaim all handles.
- Added `sync#022`: observer probes, participant FAIL -> permanent BROKEN,
  parked waiter resumes with `false`, then close succeeds after waiter cleanup.
- Validation: `make -j2` PASS; `sync#022` PASS; full `sync` suite 22/22 PASS;
  `make docs` PASS (84 sections). Full FLVM and sanitizers were not run.


## Archive 573 — Barrier terminal fan-out and close-busy validation (2026-12-04)

- Added `sync#023`: a cohort participant reaches a PANIC through an invalid
  `sync.brWait` handle while two other participants are parked at the same
  generation. The Barrier becomes permanently BROKEN and both parked waiters
  resume with `false`. The case runs in cooperative and native worker-pool modes.
- Added `sync#024`: native worker-pool cancellation of a participant parked in
  `brWait` breaks the Barrier; a delayed cohort member later calls `brWait` and
  receives `false`. The test verifies the cancelled task is terminal and the
  remaining participant completes.
- Added `sync#025`: a non-participant observer attempts `brClose` while the
  Barrier is ACTIVE. It receives `sync.br.close-busy`; the failed close does not
  mutate the Barrier. A later cohort participant failure breaks it, wakes both
  waiters with `false`, and permits close after waiter cleanup.
- Updated `sync.md`, test README, and implementation/roadmap status.
- Validation: `make -j2` PASS; `sync[23-25]` PASS; full `sync` suite 25/25 PASS;
  `make docs` PASS (84 sections). Full FLVM suite and Barrier sanitizers are not
  run in this archive.
- Remaining: Barrier-specific stress and ASan/UBSan/TSan, additional wait-graph
  composition tests with Mutex/Resource Lock/RWLock, and actual Emscripten/WASM
  browser validation when `emcc` is available.


## Archive 574 — Barrier multi-generation stress and cohort interoperability (2026-12-04)

- Added `sync#026`: four fixed participants complete 40 reusable generations
  (160 successful arrivals), repeated across five fresh runtimes in cooperative
  and native worker-pool modes.
- Added `sync#027`: eight fixed participants complete 30 generations
  (240 arrivals), with the same five-run/two-scheduler validation.
- Added `sync#028`: sixteen fixed participants complete 20 generations
  (320 arrivals), with the same five-run/two-scheduler validation.
- Added `sync#029`: two independent two-participant Barrier cohorts each
  complete two generations in the same runtime as Mutex, Resource Lock,
  RWLock, and Atomic. The coordinator exercises the lock primitives after
  both cohorts complete; the case does not claim simultaneous lock-wait/Barrier
  composition. It repeats five fresh runtimes in cooperative and native
  worker-pool modes.
- Updated `test/README.md` and `doc_src/natives/sync.md` with the stress and
  interoperability coverage.
- Validation: `make -j2` PASS; focused `sync[26-29]` 4/4 PASS; full `sync`
  suite 29/29 PASS (34.4s); `make docs` PASS (84 sections); ZIP integrity PASS.
  The full FLVM suite was not run. A focused ASan+UBSan attempt exceeded the
  300-second execution limit during build/test; TSan was not run.
- Remaining: investigate and add a dedicated wait-graph test for RWLock writer
  queue dependencies interacting with an active Barrier generation; then run
  Barrier sanitizers and no-pthreads/WASM portability checks.


## Archive 575 — Barrier/RWLock wait-graph composition (2026-12-04)

- Investigated the `sync.br.deadlock` seen in the stronger mixed ordering from
  Archive 574. The diagnostic is correct when an RWLock owner is itself waiting
  to enter a Barrier generation that still depends on a task blocked by that
  owner's RWLock: the graph contains the real cycle
  `owner -> Barrier generation -> blocked participant -> owner`.
- Added `sync#030`, a deterministic **acyclic** cross-cohort chain. Task A waits
  at Barrier A; task C owns the RWLock and waits at Barrier B; task B waits for
  C's RWLock; task D completes Barrier B. This is a dependency chain, not a
  cycle, and must complete. It passes in cooperative and native worker-pool
  modes over ten fresh runtime repetitions each.
- Added `sync#031`, the corresponding **real cycle**. An owner holds the RWLock
  while another Barrier participant queues for it; the owner then calls
  `brWait`. The wait graph must reject that call with `sync.br.deadlock`, break
  the Barrier, wake the survivor, and allow the survivor to recover/unlock the
  poisoned RWLock before observing `brWait == false`. It passes in both
  schedulers over ten fresh runtime repetitions each.
- No wait-graph algorithm change was needed: the typed graph correctly
  distinguishes the acyclic cross-cohort chain from the actual cycle. The
  Archive 574 failure was not evidence that all mixed Barrier/RWLock ordering
  was invalid; it was a genuine cycle in that particular ordering.
- Validation: `make -j2` PASS; focused `sync[30-31]` PASS; full `sync` suite
  31/31 PASS; `make docs` PASS (84 sections). Full FLVM suite not run.
  Barrier ASan/UBSan/TSan and actual Emscripten/WASM browser validation remain
  open.


## Archive 576 — Barrier single-thread portability (2026-12-04)

- Added `sync#032`, which compiles the full runtime with `__EMSCRIPTEN__` and
  without pthread linkage, then runs a two-participant Barrier through two
  reusable generations using the cooperative scheduler. Both participants
  verify `brWait == true` in both rounds; the coordinator verifies generation
  2; runtime teardown reclaims the still-ACTIVE Barrier.
- Added `test-runtime-barrier-wasm-branch` and documented the new case. This is
  a host-compiler single-thread shim test, not an actual Emscripten `emcc`
  output or browser execution.
- Validation: `make -j2` PASS; `sync[1-15]` 15/15 PASS; `sync[16-31]`
  16/16 PASS; `sync#032` PASS; `make docs` PASS (84 sections). Isolated
  ASan+UBSan checks for wait-graph and Barrier state-machine tests `sync[19-20]`
  pass. A broader ASan+UBSan attempt for `sync[19-31]` exceeded the 300-second
  execution limit while building/running the scheduler integration tests;
  runtime-level Barrier sanitizer coverage is therefore still incomplete.
  TSan, the full FLVM suite, and actual Emscripten/browser execution were not
  run.


## Archive 577 — Barrier handle-reference audit (2026-12-04)

- Completed the `brClose()` lifecycle audit and found a gap: the previous
  implementation rejected close while waiters were parked, but did not account
  for a registered participant that was still live and had not yet called
  `brWait()`. Such a task could still hold a usable Barrier ID.
- Added runtime-owned per-task Barrier handle references. Every fixed-cohort
  participant is retained at `brCreate()`; task-spawn arguments retain an
  existing Barrier handle; `brWait`, `brGen`, and `brState` register the caller.
  References are released on task terminal cleanup and spawn rollback.
- Tightened `brClose()`: the Barrier must be permanently BROKEN, have no parked
  waiters, and have no other live task references besides the closing caller.
  Runtime destruction also frees the reference list.
- Added `sync#033`, proving a still-live, not-yet-arrived cohort participant
  prevents close after another participant has broken the Barrier. The test
  verifies `sync.br.close-busy` in cooperative and native worker-pool modes.
- Updated `sync.md`, test README, and this design contract.
- Validation: `make -j2` PASS; `sync[1-20]` 20/20 PASS; `sync[21-31]`
  11/11 PASS; `sync#032` PASS; `sync#033` PASS. A combined `sync[16-32]`
  invocation exceeded the 300-second execution limit, so results are reported
  by isolated ranges/cases rather than claiming that combined invocation passed.
  Full FLVM suite and Barrier sanitizers are not run in this archive.


## Archive 578 — Barrier sanitizer and cancellation-wait audit (2026-12-04)

- ASan+UBSan with LeakSanitizer enabled now covers the typed wait graph and
  Barrier state machine (`sync#019-020`), runtime scheduler/lifecycle tests
  (`sync#021-026`), the 8- and 16-participant stress cases (`sync#027-028`),
  independent cohorts and Barrier/RWLock composition (`sync#029-031`), and the
  live-participant close regression (`sync#033`). All passed without sanitizer
  findings.
- TSan passed the native worker-pool Barrier stress case (`sync#026`), the
  cancellation/wakeup case (`sync#024`), and the real Barrier/RWLock cycle
  (`sync#031`).
- TSan exposed a cancellation/`task.wait` interleaving: the native wait bridge
  rejected a target while cancellation owned its cleanup, even though the task
  record remained valid and would shortly become terminal. Direct cancellation
  now marks cancellation ownership explicitly; `task.wait` accepts that
  cancellation cleanup but still rejects a task being destroyed. A regression
  run under TSan passes.
- Made `sync#024` deterministic by waiting until the root is also parked in
  `task.wait`, proving `brCreate` and channel setup have completed before the
  harness cancels a Barrier participant. This avoids mistaking a child parked on
  the setup channel for a child parked in `brWait`.
- Fixed missing `flat_runtime_channel_destroy` cleanup in runtime harnesses
  `sync#021-025`; LeakSanitizer had correctly exposed these harness leaks.
- Validation: `make -j2` PASS; `make docs` PASS (84 sections);
  `sync[21-25]` 5/5, `sync[26-29]` 4/4, and `sync[30-33]` 4/4 PASS. The
  sanitizer coverage above passed in focused binaries. Full FLVM suite not run.
  Actual `emcc`/browser execution remains open; `sync#032` is still only the
  cooperative host-compiler portability shim.

## Archive 579 — WASM Barrier/Wait Graph link integration (2026-12-04)

- Fixed the FLEditor Emscripten source list in `Makefile.wasm`: `VM_SRC` now
  links `src/common/flat_wait_graph.c` and `src/common/flat_runtime_barrier.c`
  alongside `flat_runtime.c`. The runtime's Barrier and deadlock-detection
  references therefore have their defining translation units in the WASM link.
- The root archive now explicitly includes `Makefile.wasm`; it must not be
  omitted from source archives because the top-level `Makefile` invokes it for
  `fleditor-wasm` and `rebuild`.
- Validation in this environment: `make -f Makefile.wasm -n EMCC=echo
  fleditor-wasm` lists both source files; `make test-runtime-barrier-wasm-branch`
  compiles the cooperative branch; `bin/run_tests 'sync[32]' -v` passes.
  Actual Emscripten linking/browser execution is still pending because `emcc`
  is not installed in this environment.
