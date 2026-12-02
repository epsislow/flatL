# 140 — Sync Module Architecture

## Status

Architecture decision checkpoint for archive 540. This plan defines the execution and ownership contract for the future public `sync` native module. It does **not** implement public mutexes, atomics, queues, or new FlatL syntax.

The existing internal synchronization layer (`FlatMutex`, `FlatCond`, scheduler mutexes, Channel gates and worker dispatch state) remains separate from the user-facing `sync.*` API.

## 1. Execution model — decision

FlatL has two supported runtime execution modes, not two different task models:

| Host/runtime mode | Task scheduling | Actual parallel VM execution |
|---|---|---|
| Cooperative scheduler | Ready-queue scheduling and VM quanta on the calling thread | No; one VM quantum executes at a time |
| Native runtime worker pool | The same runtime task registry, ready queue, dispatch ownership and VM-quanta | Yes; different task VMs may execute simultaneously on separate native OS worker threads |
| FLEditor WASM | Cooperative scheduled runtime on the browser/WASM thread | No; this build does not start pthread workers or Web Workers |

The native worker pool already exists (`flat_runtime_workers_start()` / `flat_runtime_workers_join()`). Each worker asks the shared scheduler for at most one VM quantum per turn. The scheduler mutex protects selection, dispatch ownership and state publication; `flat_vm_step()` and native handlers run outside that mutex. Dispatch tokens prevent two workers from owning the same task simultaneously. A runtime can have up to 256 workers; the worker pool is an optional host decision, not an implicit effect of `task.spawn()`.

Therefore:

- `task.spawn()` always creates a normal runtime task. It does not promise simultaneous execution.
- Under the cooperative scheduler, spawned tasks interleave at scheduler yields/quanta.
- Under the native worker pool, runnable independent tasks can make progress concurrently, subject to worker count, task readiness and native-module capability admission.
- `task.spawnFor(..., { mode: 'parallel' })` permits multiple handler tasks to be active; it does not override the host's scheduler mode. In WASM, `parallel` means concurrent runnable tasks that are cooperatively interleaved.
- The current worker pool is native-only. FLEditor's current WASM execution remains single-threaded.

## 2. Task, VCX and Channel ownership

### Task / VM

Every ordinary `task.spawn()` child receives a fresh VM and private VCX. Its declared block arguments are deep-copied from the parent into the child's independent value pools. The child does not inherit the parent's other variables. Event-handler dispatch also creates a fresh VM/VCX per handler task.

A VM and its active VCX are owned by one task execution at a time. The scheduler dispatch state guarantees that a task cannot be stepped by two workers concurrently. A task may migrate between worker threads between quanta; code must not rely on thread affinity or thread-local state persisting across quanta.

### VCX

`vcx` contexts are VM-local variable-storage contexts. `vcx.create()`, `vcx.set()`, `vcx.varsCopy*()` and related operations do not create a cross-task shared-memory object. A numeric VCX ID from one VM is not a transferable shared context handle for another task's VM. Passing a value to `task.spawn()` copies it; it does not create shared mutation.

Consequently, public synchronization primitives must not be implemented by exposing a VCX pointer, sharing a `VmState`, or treating a VCX numeric ID as a process-wide address. Cross-task state sharing continues to use explicit runtime-owned resources such as `Channel`, or future dedicated shared-value handles.

### Channel

A Channel is a runtime-owned shared resource addressed by a numeric runtime-local ID. It has its own mutex gate and transaction owner task ID. Its existing transaction semantics (snapshot, commit, revert, automatic rollback on owner terminal state, scheduler-aware contention) remain unchanged.

A public `sync.mutex` is a general exclusion primitive; it is not a replacement for Channel transactions and does not make arbitrary VM-local values shared. To share data, tasks must still use Channel operations or a future explicitly shared-value API.

## 3. Public sync primitive contract

All public handles are runtime-local opaque numeric IDs, never native pointers or OS synchronization objects. The runtime owns their registries and waiter references. Handles are not transferable between runtimes. Invalid, stale, wrong-runtime, or already-destroyed handles fail deterministically.

All waits are scheduler-aware:

1. A native operation checks/updates primitive state under the runtime scheduler mutex (or a primitive-local short critical section with a documented lock order).
2. If the operation cannot complete immediately, the current task records a wait reason and dependency, transitions to `WAITING`, and returns control to the VM scheduler.
3. The native instruction is retried after wakeup; the operation must be idempotent with respect to the wait/retry boundary.
4. A wakeup publishes the task through the existing ready queue. It must not execute VM code from the releasing task or host callback.
5. No public primitive may block an OS worker thread while waiting for another FlatL task to run.

Waits participate in task wait-cycle detection where there is a known owner/dependency. Primitive ownership and waiter records are released on every terminal task path (`COMPLETED`, `FAILED`, `CANCELLED`) and on runtime teardown.

## 4. Initial primitive contracts

### 4.1 Mutex — first implementation target

Proposed surface:

```text
sync.mutexCreate() -> handle
sync.mutexLock(handle) -> true
sync.mutexUnlock(handle) -> true
sync.mutexState(handle) -> object
sync.mutexRecover(handle) -> true
sync.mutexDestroy(handle) -> true
```

Contract:

- Non-reentrant, task-owned mutex; at most one owner task ID.
- Contended `mutexLock()` suspends the caller as `WAITING`; it never blocks an OS worker on a condition variable.
- Waiters are FIFO and ownership handoff is direct/non-barging. Unlock wakes the next eligible waiter; it does not run that task inline.
- Recursive lock by the owner is a deterministic `sync.mutex.recursive` error rather than an implicit recursive acquisition.
- Unlock by a non-owner, destroy while owned, and destroy with waiters are rejected.
- If an owner reaches any terminal state while holding the mutex, runtime cleanup releases ownership and marks the mutex `POISONED`. The next lock attempt must not silently succeed as though protected data were consistent.
- `mutexRecover()` is an explicit recovery acquisition for a poisoned mutex. The recovering task owns the mutex while it repairs application state; a successful unlock after recovery returns the mutex to `UNLOCKED`. If the recovery owner terminates before unlocking, it remains poisoned.
- `mutexState()` returns a snapshot object with at least `state`, `ownerTaskId` (0 when absent) and `waiterCount`; it is diagnostic and does not confer ownership.
- A poisoned mutex with no owner/waiters may be destroyed. It cannot be reset to healthy without the explicit recovery path.

The primitive's internal state transitions and waiter registration must be atomic with respect to task cancellation, task destruction and wakeup publication. The implementation must avoid holding the scheduler mutex while executing VM code or invoking unrelated native handlers.

### 4.2 WaitGroup — second target

Proposed surface:

```text
sync.waitgroupCreate() -> handle
sync.waitgroupAdd(handle, delta) -> true
sync.waitgroupDone(handle) -> true
sync.waitgroupWait(handle) -> true
sync.waitgroupCount(handle) -> number
sync.waitgroupDestroy(handle) -> true
```

Contract:

- Counter is nonnegative; underflow is rejected.
- `waitgroupWait()` suspends the calling task while count is positive and resumes when the count reaches zero.
- The zero transition and waiter wakeup are one atomic state transition.
- Positive `Add` is permitted while the count is already positive. If the count is zero and a `Wait` observes completion, the group becomes `COMPLETE`; later `Add` is rejected. Callers must add before publishing work that may complete the group.
- A group is one-shot for its first release. A later generation/reuse contract is deferred rather than silently permitting Add-vs-Wait races.
- Manual `Done` is supported initially. A later `waitgroupSpawn`/task-spawn association may increment before a child becomes runnable and decrement exactly once on every child terminal path; it must not be simulated by user code that can forget `Done`.
- Destroy is allowed only after completion and when no waiter/reference remains.

### 4.3 Once — deferred block-execution design

Required state machine: `UNSTARTED -> RUNNING -> DONE`. Concurrent callers wait while one initializer runs. Successful completion publishes `DONE`; `FAIL`/`PANIC` returns to `UNSTARTED` so a later caller may retry. External side effects are not rolled back.

The exact FlatL surface is deferred: an operation that executes a named FlatL block needs a VM continuation/return contract and must not be approximated by a manual begin/done pair that can strand `RUNNING` forever.

### 4.4 Atomic numeric values — deferred representation decision

Initial operations under consideration: create, load, store, add, subtract, exchange and compare-and-swap. Values must have an explicit integer range and overflow contract. The initial API will use one strong, documented ordering model and will not expose architecture-specific memory-order flags. Arbitrary LIST/OBJECT/VCX mutation is out of scope.

### 4.5 Read/write lock and barrier — later

RWLock is deferred until Mutex is proven; its writer fairness policy must be explicit. Barrier is separate from WaitGroup because it has fixed cohort/participant-loss semantics.

## 5. Native worker and module capability interaction

The public sync module must use only runtime-owned state protected by the runtime's synchronization contract. Its short bookkeeping operations may run concurrently across independent task VMs. The implementation must not hold a process-wide native invocation gate while a task is suspended, nor hold a scheduler/primitive mutex across a VM quantum.

Native worker startup continues to preflight module manifests and reject `UNSUPPORTED` modules. A sync module capability declaration must be justified by its actual lock ownership and lifetime rules; it is not automatically `THREAD_SAFE` merely because its C code uses a mutex. The cooperative WASM build uses the same public semantics through the cooperative scheduler, with no pthread dependency.

## 6. Lock ordering and lifetime

- Runtime scheduler mutex protects task registry/state, wait graph, primitive registry membership, ownership transitions and waiter-to-task references.
- Primitive-local locks, if needed, are never nested with the scheduler mutex unless one global order is documented and tested. Prefer the scheduler mutex for small primitive state transitions in the first implementation.
- Never hold a Channel gate while acquiring the scheduler mutex; retain the existing Channel unlock-before-wakeup rule.
- Never hold the scheduler mutex while stepping a VM, executing FlatL code, performing I/O, or waiting on a condition variable.
- A task's terminal cleanup releases owned mutexes, unregisters waiters, and resolves WaitGroup task associations exactly once before the task record/VM can be destroyed.
- Runtime destruction requires no active tasks, no worker threads, and no outstanding primitive handles/waiter references (unless a later explicit runtime-owned bulk-destroy contract is introduced).

## 7. Implementation sequence after this architecture gate

1. Add runtime-owned primitive registry and mutex state machine; integrate task wait/retry, wakeup, poison and terminal cleanup.
2. Add deterministic native tests for uncontended/contended lock, FIFO handoff, recursion rejection, non-owner unlock, destroy-busy, poison on success/fail/panic/cancel, explicit recovery and repeated worker-pool stress.
3. Run the same mutex semantics through cooperative scheduling and native worker-pool scheduling. FLEditor WASM must remain cooperative and build without pthreads.
4. Add WaitGroup and its Add-vs-Wait/underflow/terminal-path tests; only then add automatic task association.
5. Design Once block continuation and Atomic integer representation separately before implementation.
6. Consider RWLock and Barrier only after concrete use cases and fairness/cancellation contracts are established.
7. Design the in-process task/message queue as a separate module/plan. It may use sync primitives internally but must define bounded capacity, send/receive waiting, close, cancellation, ownership, delivery/acknowledgement and overflow semantics independently. It is not a RabbitMQ wire-protocol implementation.

## 8. Architecture checkpoint validation

- `make docs` — PASS (83 sections).
- `flvm[39]` — PASS: concurrent access to a shared runtime Channel.
- `flvm[40]` — PASS: request-only cancellation across task lifecycle states.
- `flvm[42-44]` — PASS: actual native worker-pool task concurrency, nested `task.wait()` with contended Channel transactions, and wait-graph/Channel-waiter cancellation.
- `perf#33` — PASS: real one-socket and two-socket UDP E2E benchmark through the compiled WASM module and FLT1 relay.

These are focused architecture/regression checks, not a claim that the entire FLVM suite was rerun for this documentation-only checkpoint.

## 9. Acceptance criteria

- The docs and tests distinguish cooperative interleaving from actual native multi-threaded execution.
- No public sync wait blocks an OS worker thread.
- No two workers execute the same task VM concurrently.
- A task's VM/VCX remains private; cross-task data sharing is explicit.
- Mutex ownership cannot leak across task terminal states; poisoned state is observable and requires explicit recovery.
- WaitGroup cannot underflow or race a zero-observing Wait with a later Add.
- Cancellation, PANIC, FAIL and runtime teardown release every waiter/owner reference exactly once.
- Both cooperative and native worker modes pass the same behavioral contract; WASM remains single-threaded.

## 10. Follow-up API decisions — Plan 141

After this architecture checkpoint, the public API naming and Phase I scope
were refined in [Plan 141](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md). The
user-approved names are `mx` (Mutex), `nl` (Named Lock), `rl` (namespace +
keys Resource Lock), `wg` (task-ID WaitGroup), `oc` (Once) and `at` (Atomic).
The earlier draft spellings `mutex*` / `waitgroup*` and counter-based
WaitGroup proposal in this document are superseded by Plan 141. In particular,
`wgAdd` registers task IDs, `wgClose` seals registration, and `wgWait` waits
for all registered tasks to become terminal.

Plan 141 also separates the work into Phase I (Stages 541–548) and Phase II,
which defers `rw` and `br` until the core primitives are implemented and
validated. The architecture decisions in Sections 1–3 of this document remain
applicable.
