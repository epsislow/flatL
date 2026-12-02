# Runtime synchronization primitives

**Status:** deferred design track; not in the current implementation sequence  
**Dependency:** FlatL task scheduler and runtime-owned resource lifecycle

This plan records the proposed **user-facing runtime synchronization API** for
FlatL. It is separate from the internal platform/runtime synchronization
already implemented in `include/flat_sync.h`, `flat_scheduler_sync`, the
runtime `scheduler_mutex`, and the Channel gate. See plans 10–14 for that
internal foundation; those primitives protect the VM/runtime and are not
exposed as FlatL `sync.*` operations.

The immediate implementation priority remains raw TCP, followed by UDP, in
`plans/80_RAW_SOCKET_TRANSPORTS.md`. This public API track must not delay that
work.

> **Current authoritative plan:** the public API names, WaitGroup task-ID
> registration model, Resource Lock semantics and phased implementation order
> are updated in [Plan 141](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md). This file
> is retained as the original deferred-design note; where it differs from
> Plan 141, Plan 141 takes precedence.

## Design principles

- Synchronization is scheduler-aware. A FlatL task waiting for a primitive is
  moved to `WAITING`; it must not block an OS worker thread.
- Runtime-owned numeric handles are exposed to FlatL. Native pointers and OS
  synchronization objects are never exposed.
- Every primitive participates in task terminal cleanup (`SUCCESS`, `FAIL`,
  `PANIC`, `CANCELLED`) and runtime destruction.
- Wait queues, ownership, fairness, and invalid-state behavior are explicit.
- These primitives are independent of Channel transactions. Channels retain
  their snapshot/commit/revert semantics; a mutex is a generic exclusion
  primitive and does not replace a Channel lock.

## S1 — Mutex

Proposed surface: create, lock, unlock, state, destroy.

- One owning task at a time; reentrant locking is not assumed.
- Contended lock suspends the FlatL task and retries the native instruction
  after the owner releases the mutex.
- Waiters are scheduler-managed; no worker thread blocks in an OS mutex while
  waiting for another FlatL task to run.
- If an owner terminates while holding the mutex, runtime cleanup releases the
  ownership and marks the mutex `POISONED`. It must not silently treat
  potentially inconsistent shared data as healthy.
- An explicit recovery operation/policy must be designed before implementation.
- Destroy is allowed only when unlocked and without waiters, unless a later
  explicit cancellation contract is added.

## S2 — WaitGroup

Proposed surface: create, add, done, wait, destroy.

- Supports a dynamic task count and scheduler-aware wait.
- Add/done updates are synchronized with the transition to zero. The contract
  must prohibit or precisely define Add racing with a Wait that observes zero.
- Prefer task-spawn integration that increments before a child becomes
  runnable and decrements automatically on every terminal task path. Manual
  add/done may remain for non-task work, but forgotten `done` must not be able
  to strand a wait forever when the runtime owns the child lifecycle.
- A WaitGroup is not a reusable barrier; a barrier is a separate future design.

## S3 — Once

Proposed surface: create and run-once operation around a block.

- States: `UNSTARTED`, `RUNNING`, `DONE`.
- Concurrent callers wait while one task runs the initializer.
- Successful completion transitions to `DONE`; later callers return without
  re-running the initializer.
- `FAIL`/`PANIC` returns the state to `UNSTARTED` so a later caller can retry.
- The runtime cannot roll back external side effects made before failure; this
  limitation must be explicit. Avoid exposing a manual begin/done pair that
  can leave the state permanently `RUNNING`.

## S4 — Atomic values

Initial scope is numeric values with runtime-owned handles, not arbitrary
VCX/list/object mutation. Candidate operations: load, store, add, subtract,
exchange, compare-and-swap. Define a simple strong memory-ordering contract
before implementation; do not expose architecture-specific ordering knobs in
an initial version.

## S5 — Read/write lock

Defer until Mutex is proven. Multiple readers may hold the lock concurrently;
writers are exclusive. The design must specify writer preference or another
fairness rule so a continuous reader stream cannot starve writers.

## S6 — Barrier

Defer. A barrier has fixed/cohort participant semantics and is not equivalent
to a dynamic WaitGroup. Its cancellation and participant-loss behavior require
separate design.

## Suggested implementation order

1. Mutex with task ownership, scheduler-aware waiting, poison state, and
   terminal-path cleanup.
2. WaitGroup with task lifecycle integration.
3. Once with retry after failed initialization.
4. Numeric atomic values.
5. Read/write lock.
6. Barrier only if a concrete use case requires it.

## Acceptance criteria

- No contended primitive blocks an OS worker thread.
- PANIC/FAIL/CANCEL paths cannot leak ownership or strand waiters forever.
- Poisoned mutexes cannot be mistaken for healthy unlocked mutexes.
- WaitGroup count cannot underflow and Add-vs-Wait behavior is deterministic.
- Runtime teardown releases all primitive registries and waiter references.
- Automated tests use `bin/run_tests`; concurrency tests include repeated
  worker-pool runs and sanitizer coverage.
