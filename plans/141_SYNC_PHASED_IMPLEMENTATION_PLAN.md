# 141 — Sync Module: phased public API and implementation plan

## Status

Architecture and sequencing plan agreed for the next implementation track.

This plan supersedes the earlier provisional public API spellings and WaitGroup
counter model in Plans 81 and 140 wherever they conflict with the decisions
below. Plan 140 remains the historical architecture checkpoint for the
scheduler, task/VM ownership and runtime-local handle model.

Step 1 (`mx`) is implemented in Archive 542 and documented in Plan 142.
Step 2 (`nl`) is implemented in Archive 543 and documented in Plan 143.
Step 3 (`rl`) is implemented in Archive 544 and documented in Plan 144.
Step 4 (`wg`) is implemented in Archive 547 and documented in Plan 145.
Step 5 (`oc`) is implemented in Archive 548 and documented in Plan 146.
Step 6 (`at`) is implemented in Archive 549 and documented in Plan 147.
Step 7 (cross-primitive lifecycle integration) is implemented in Archive 550
and documented in Plan 148. Step 8 has stress, sanitizer and single-thread shim coverage in Archive 551.
The user subsequently reported a successful actual Emscripten WASM build via
`make rebuild` and `sync` 9/9 PASS. The interactive FLEditor browser run of
the cooperative sync example remains open (Plan 149). Archive numbers identify
generated source snapshots only; the numbered steps in this plan are an
independent 1-based implementation sequence. Phase I is not complete until
that final browser check is confirmed.

## 1. Goals and boundaries

The public `sync` native module provides scheduler-aware coordination between
FlatL tasks. Its handles are runtime-owned, opaque numeric IDs. They are not
VCX IDs, VM-local resource IDs, native pointers or OS mutex handles.

The module must work with both existing execution modes:

- Cooperative scheduling: waiting suspends the FlatL task and returns control
  to the scheduler; it does not block the calling thread.
- Native worker pool: different task VMs may execute on different OS worker
  threads, but a contended sync operation still suspends the FlatL task rather
  than blocking a worker thread.

FLEditor WASM remains cooperative and single-threaded. It uses the same public
semantics without starting pthreads or Web Workers.

`sync` is separate from Channel transactions. `channel.lock/unlock/revert`
continues to protect a Channel transaction with snapshot/commit/revert
semantics. `sync.mx` protects a general critical section; `sync.nl` coordinates
by a name; `sync.rl` reserves a set of named resources. None of these makes
VM-local variables shared. Shared mutable application data still requires a
runtime-owned shared resource such as Channel.

The in-process task/message queue is a separate module/design track. It may
use `sync` internally, but queue capacity, delivery, acknowledgement,
backpressure and close semantics are not part of this plan.

## 2. Naming convention

Use short two-character primitive prefixes under `sync`:

| Prefix | Primitive | Phase |
|---|---|---|
| `mx` | Mutex | I |
| `nl` | Named Lock | I |
| `rl` | Resource Lock (namespace + keys) | I |
| `wg` | WaitGroup | I |
| `oc` | Once | I |
| `at` | Atomic numeric value | I |
| `rw` | Read/Write Lock | II |
| `br` | Barrier | II |

Use action suffixes such as `Create`, `Lock`, `TryLock`, `Unlock`, `Wait`,
`Add`, and `Close`. Keep the public spelling compact and consistent.

## 3. Phase I — Core Synchronization

### 1. Mutex (`mx`)

Implementation checkpoint: Archive 542 adds the first public `sync.mx*` runtime primitive and `sync#001`. The implementation includes `mxCreate`, `mxLock`, `mxUnlock`, `mxClose`, plus `mxState`/`mxRecover` for the required poison-recovery contract. See [Plan 142](142_SYNC_MUTEX_IMPLEMENTATION.md) for implementation and validation details.

Public API:

```text
sync.mxCreate() -> mutexId
sync.mxLock(mutexId)
sync.mxUnlock(mutexId)
sync.mxState(mutexId)
sync.mxRecover(mutexId)
sync.mxClose(mutexId)
```

`mxState` reports `UNLOCKED`, `LOCKED`, `POISONED`, or `RECOVERING`.
`mxRecover` is required after acquiring a mutex whose previous owner
terminated without unlocking; the caller repairs protected data before calling
it, then unlocks to clear poison.

Contract:

- Non-reentrant and owned by one runtime task ID at a time.
- A contended `mxLock` suspends the task using the scheduler wait graph and
  ready queue. It never blocks an OS worker thread.
- Waiters use FIFO ordering with direct, non-barging ownership handoff.
- Recursive acquisition by the owner is a deterministic error.
- Unlock by a non-owner is an error.
- Close is rejected while the mutex has an owner or waiters.
- If an owner terminates (`COMPLETED`, `FAILED`, `CANCELLED`, or PANIC path)
  without unlocking, cleanup removes ownership and marks the mutex POISONED.
  The next owner must not silently treat potentially inconsistent protected
  data as healthy. A deliberate recovery path is required.
- Runtime teardown releases the registry and all waiter references.

Acceptance tests include uncontended lock/unlock, FIFO contention, non-owner
unlock, recursive lock, close while owned/waited, owner failure/cancellation,
poison recovery, cooperative scheduling and native worker contention.

### 2. Named Locks (`nl`) — implemented in Archive 543

Public API:

```text
sync.nlLock(name)
sync.nlTryLock(name)
sync.nlUnlock(name)
```

There is no explicit create or close operation. The name identifies a lock in
a runtime-wide registry; the first acquisition creates the entry, and an idle
entry is reclaimed after the final owner/waiter leaves.

Implemented contract:

- Names are non-empty strings of at most 255 bytes, compared exactly and
  case-sensitively.
- The registry is shared by all VM tasks and native workers in one
  `FlatRuntime`, not across runtimes or processes.
- Ownership belongs to a FlatL task ID, not an OS worker thread.
- `nlLock` waits scheduler-aware when another task owns the name.
- `nlTryLock` never waits; it returns `true` on acquisition and `false` when
  another task owns the name.
- `nlUnlock` is valid only for the owning task.
- Named Locks are non-reentrant; recursive acquisition is an error.
- Waiters use FIFO ordering and direct ownership handoff; cancellation removes
  a waiter without disturbing the owner.
- Owner completion, FAIL/PANIC or cancellation automatically releases the
  name and wakes the next waiter. Named Locks do not poison because they are
  advisory coordination and do not know the state of application data.
- Waiting while holding a Channel transaction is rejected.
- There is no timeout parameter in this initial API. Timed acquisition is a
  possible later extension using scheduler-managed deadlines.

`sync#002` covers cooperative FIFO handoff, busy try-lock, independent names,
non-owner unlock, recursive acquisition, owner failure cleanup, deadlock
cycle detection, worker-pool contention and one-shot runtime teardown.

### 3. Resource Locks (`rl`)

Proposed public API:

```text
sync.rlCreate() -> resourceLockId
sync.rlLock(resourceLockId, namespace, keys)
sync.rlTryLock(resourceLockId, namespace, keys)
sync.rlUnlock(resourceLockId, namespace, keys)
sync.rlIsLocked(resourceLockId, namespace, key)
sync.rlHasLock(resourceLockId, namespace, key)
sync.rlClose(resourceLockId)
```

A resource is identified by the pair `(namespace, key)`. For example,
`('product', 101)` identifies `product:101`, while `('order', 101)` is a
different resource. The namespace is a string. Keys are scalar identifiers
(numbers or strings); key type is preserved, so numeric `101` and string
`'101'` are distinct unless a later explicit canonicalization decision says
otherwise. One call's key list must use a supported, deterministic shape.

Contract:

- The Resource Lock handle is runtime-owned and transferable to child tasks
  as an opaque numeric ID using the existing `task.spawn()` argument-copy
  behavior.
- `rlLock` is all-or-nothing for the complete `(namespace, keys)` request.
  If every requested resource is available, all are acquired atomically. If
  any is owned by another task, none are acquired and the caller waits.
- `rlTryLock` applies the same atomic all-or-nothing rule but never waits. On
  conflict, it acquires nothing.
- Duplicate keys in one request are rejected. Numeric and string keys remain
  distinct, and input ordering does not affect set identity.
- Keys are treated as a set for ownership. Input ordering must not change the
  identity of the requested set.
- Ownership is task-based. A task may release only resources it owns.
- `rlUnlock` may release a subset of the keys previously acquired by that
  task, while retaining the remaining keys. It must reject keys not owned by
  that task in the specified namespace.
- A task terminal path automatically releases all Resource Locks it owns.
- `rlClose` is rejected while any resource is owned or any waiter references
  the handle. Close does not forcibly unlock resources owned by other tasks.
- `rlIsLocked` and `rlHasLock` are instantaneous, read-only snapshots and do
  not reserve or wait for the resource. They are informational only; use the
  acquire APIs to synchronize safely.
- Resource Lock failure paths expose distinct PANIC identifiers for invalid
  handles/namespaces/keys, duplicate keys, recursive acquisition, non-owner
  unlock, busy/referenced close, deadlock and Channel-transaction wait rejection.
- Acquisition fairness is FIFO among overlapping requests. Later disjoint
  requests may proceed around an earlier blocked request; later overlapping
  requests may not barge onto any key requested by an earlier waiter.
- Registry scope is one FlatL runtime. It is not a distributed lock service.

Tests cover disjoint keys, same key/different namespace, overlapping lists,
all-or-nothing failure, try-lock failure, partial unlock, non-owner unlock,
duplicate keys, cancellation/PANIC cleanup, fairness and parallel worker
contention.

### 4. WaitGroup (`wg`)

Implemented in Archive 547. Public API:

```text
sync.wgCreate() -> waitGroupId
sync.wgAdd(waitGroupId, taskIdsList)
sync.wgClose(waitGroupId)
sync.wgWait(waitGroupId) -> summary
```

This is task-ID based, not a manually maintained numeric counter. There is no
public `wgDone()` operation: the runtime observes terminal task states and
completes registrations automatically.

Contract:

- `wgAdd` atomically registers a non-empty list of up to 4096 task IDs. Each
  ID must identify a task in the same runtime. Duplicate registration in one
  list or across Add calls is rejected without partial registration.
- A task already terminal when registered is recorded immediately; live tasks
  are observed until their terminal state.
- `wgClose` seals the group and rejects all later `wgAdd` calls. A second
  Close is rejected.
- `wgWait` is valid only after Close and suspends the caller until every
  registered task reaches a terminal state. It waits for all tasks even if
  one fails, panics or is cancelled. Multiple concurrent waiters receive the
  same summary.
- The summary contains `total`, `completed`, `failed`, `cancelled` and
  `panicked`; `failed` includes PANIC and `panicked` is its subset. Retain
  task IDs and use `task.result(taskId)` for individual exit codes and
  diagnostics.
- Empty, closed groups complete immediately. Close does not cancel tasks.
  A task cannot wait on a group containing itself. Waiting while holding an
  open Channel transaction is rejected. Wait-graph cycles are detected.
- Cancelling a waiter removes it from the group queue. Cancellation of a
  registered task is recorded as a terminal outcome and wakes waiters when
  the whole group completes.
- The group does not own task records. It is reclaimed after the final
  concurrent waiter returns; a completed group never waited remains until
  runtime teardown. There is no explicit destroy or generation/reuse API.

Focused tests live in `test/cases/sync/004_wait_group`. They cover empty groups,
multiple Add calls, atomic rollback for invalid/duplicate IDs, already-terminal
tasks, Add after Close, repeated Close, Wait before Close, self-wait, Channel
transaction rejection, all terminal outcomes, concurrent waiters, waiter
cancellation, cooperative scheduling, native worker-pool scheduling and
source/FLEditor examples.

### 5. Once (`oc`) — implemented in Archive 548

Public API:

```text
sync.ocCreate() -> onceId
sync.ocRun(onceId, #initializer)
sync.ocClose(onceId)
```

The initializer is a bytecode block in the same VM/task context. `ocRun()`
uses a native-to-VM continuation: the native reserves the initializer, the VM
pushes a continuation-aware call frame, and the runtime is notified when that
frame returns normally. A yield inside the initializer preserves the frame.
This is not a user-managed begin/done pair.

Implemented contract:

- State machine `UNSTARTED -> RUNNING -> DONE`.
- Exactly one task executes the initializer at a time; concurrent callers
  wait scheduler-aware.
- Successful initializer completion publishes DONE; later callers return
  without executing it again.
- FAIL/PANIC, VM failure or owner cancellation returns the state to UNSTARTED
  so a later caller can retry.
- External side effects performed before a failed initializer are not rolled
  back.
- Recursive owner entry and wait cycles are rejected. `ocRun()` is rejected
  while the caller owns an open Channel transaction unless the handle is
  already DONE, because the initializer block may suspend.
- `ocClose()` is allowed only when the handle is not RUNNING and no waiters
  remain active. The caller must ensure no other task can start using it.

The VM continuation contract is documented and covered by `sync#005`.
Successful normal block return publishes DONE. `OK` ends the current task and
is also treated as successful initializer completion; FAIL/PANIC and
cancellation are handled by terminal task cleanup and reset the Once state.
See [Plan 146](146_SYNC_ONCE_IMPLEMENTATION.md) for implementation details and
focused validation.

### 6. Atomic (`at`)

Implemented in Archive 549 and documented in Plan 147. Public API:

```text
sync.atCreate(initialValue) -> atomicId
sync.atLoad(atomicId) -> s64
sync.atStore(atomicId, value) -> BOOL
sync.atAdd(atomicId, delta) -> s64  # new value
sync.atExchange(atomicId, value) -> s64  # previous value
sync.atCompareExchange(atomicId, expected, desired) -> BOOL
sync.atClose(atomicId) -> BOOL
```

Contract:

- Atomic values use one signed 64-bit integer domain. Operands must be whole
  numeric values that fit `INT64_MIN..INT64_MAX`; use explicit FlatL integer
  suffixes such as `0:s64`. Untyped numeric literals are `f64` and are rejected.
- `atStore` returns true after storing; `atAdd` returns the new value;
  `atExchange` returns the previous value. Strong `atCompareExchange` returns
  true only when the expected value matched and the desired value was stored.
- `atAdd` checks overflow and raises `sync.atAdd.overflow` without modifying
  the value. No wrapping or saturation is performed.
- Every operation is linearized under the runtime scheduler mutex, providing
  one sequentially consistent total order. Operations are synchronous, short
  and non-waiting; task ownership is not attached to an atomic handle.
- Handles are runtime-local and transferable between tasks. `atClose` removes
  the handle; callers must ensure no other task will use it afterwards.
- LIST/OBJECT/VCX mutation and arbitrary shared objects remain out of scope.


### 7. Cross-primitive integration and lifecycle audit — implemented in Archive 550

- [x] Audit runtime ownership and the shared opaque numeric handle sequence across `mx`, `rl`, `wg`, `oc` and `at`; `nl` remains name-addressed.
- [x] Confirm task ownership/wait reasons, wait-graph edges, FIFO/non-barging behavior and cancellation/terminal cleanup in the focused primitive cases.
- [x] Fix direct runtime teardown so unclosed Once and Atomic registries are reclaimed by `flat_runtime_destroy()`, matching WaitGroup ownership and documented lifecycle.
- [x] Add `sync#007` mixed-primitive coverage for shared handle identity, Mutex/Resource/Named Lock use, WaitGroup completion, Once initialization, Atomic updates and direct runtime teardown in cooperative and worker-pool modes.
- [x] Document Channel transaction separation and static `sync` module admission.
- [x] Add a composed source example and FLEditor example.

See [Plan 148](148_SYNC_CROSS_PRIMITIVE_LIFECYCLE_AUDIT.md). Stress, sanitizer and single-thread shim validation are recorded in Step 8. The user reports the actual Emscripten link passed; the FLEditor browser example check remains pending.

### 8. Stress, sanitizer and portability validation — partial in Archive 551

- [x] Add a deterministic four-worker mixed-primitive stress test (`sync#008`) that repeats both cooperative and native worker-pool runtime lifecycle paths.
- [x] Run ten stress rounds under ASan+UBSan with leak detection enabled.
- [x] Run five stress rounds under TSan; no race report was emitted.
- [x] Compile and run the complete Phase I sync integration program through the `__EMSCRIPTEN__` single-thread shim without pthread linkage (`sync#009`).
- [x] Run the existing `make test-emscripten-no-pthreads` scheduler/thread-shim contract test.
- [x] Build actual FLEditor WASM with `emcc` (user-reported `make rebuild`: `fleditor-wasm-clean OK`, `fleditor-wasm OK`).
- [ ] Run the cooperative sync example in FLEditor in a real browser and confirm normal completion.

Use the existing `bin/run_tests` framework only. Do not claim native parallelism from cooperative-only tests. See [Plan 149](149_SYNC_STRESS_SANITIZER_PORTABILITY.md).

## 4. Phase II — Advanced Synchronization (design in Plan 150)

Phase II implementation starts only after Phase I APIs and lifecycle behavior
are stable. The detailed Phase II API proposal, fairness rules, participant
semantics, failure behavior and acceptance matrix are recorded in [Plan 150](150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md).

### Read/Write Lock (`rw`)

Candidate surface: `rwCreate`, `rwReadLock`, `rwReadUnlock`, `rwWriteLock`,
`rwWriteUnlock`, `rwClose`.

Required design decisions: writer fairness/preference, reader batching,
upgrade/downgrade policy (initially likely unsupported), owner tracking,
wait-graph integration, cancellation cleanup and close rules. Prevent
indefinite writer starvation.

### Barrier (`br`)

Candidate surface: `brCreate(participantCount)`, `brWait`, `brClose`.

A Barrier is not a WaitGroup. It coordinates a fixed cohort/generation at a
rendezvous point. Define participant identity, repeated generations,
participant cancellation/failure, broken-barrier behavior, timeout and
recovery before implementation. Do not infer participant-loss behavior from
WaitGroup semantics.

No `rw` or `br` implementation is part of Phase I or Archives 542–551. Plan 150 is a design proposal only; implementation requires approval of its open decisions and completion of the remaining Phase I browser validation.

## 5. Shared implementation requirements

All Phase I primitives must:

- Use runtime-owned registries and opaque runtime-local numeric handles where
  applicable; Named Locks use names as lookup keys.
- Associate ownership and waiting with task IDs, never worker-thread IDs.
- Suspend FlatL tasks through the scheduler and never block an OS worker while
  waiting for another FlatL task.
- Publish wakeups through the existing ready queue; never execute another VM
  inline from an unlock operation.
- Integrate with wait-graph cycle detection where an owner/dependency exists.
- Handle cancellation, FAIL, PANIC, task destruction and runtime teardown
  without leaked owners, waiters or registry references.
- Preserve the existing Channel snapshot/commit/revert contract unchanged.
- Avoid lock-order inversions with scheduler, Channel and worker-pool locks.
- Use existing `bin/run_tests` tests; do not introduce Python test runners.

## 6. Out of scope

- Cross-process or distributed named/resource locks.
- Replacing Channel transactions with Mutex or Resource Locks.
- Sharing VM-local VCX memory between tasks.
- RabbitMQ protocol compatibility or broker networking.
- Public RWLock and Barrier in Phase I.
- OS-thread blocking waits in native module handlers.

## 7. Definition of done

Phase I is complete only when Steps 1–8 have implementation, focused
regression tests, native worker-pool stress, cooperative/WASM validation,
sanitizer coverage where supported, and updated user documentation. A
successful documentation build alone is not implementation completion.

Phase II (`rw`, `br`) remains explicitly deferred and receives its own plan
and acceptance criteria when Phase I is complete.
