# Native module `sync` — task synchronization primitives

The `sync` module exposes runtime-owned synchronization primitives for FlatL
tasks. Handles are positive numeric IDs owned by one `FlatRuntime`; they are
not VM resource IDs, VCX IDs, pointers or OS synchronization handles. A mutex
handle may be passed to child tasks as a normal numeric argument to
`task.spawn()`.

```flat
use native task
use native sync

#main
  mutex = sync.mxCreate()
  first = task.spawn(#worker, mutex, 1)
  second = task.spawn(#worker, mutex, 2)
  task.wait(first)
  task.wait(second)
  sync.mxClose(mutex)
  OK

#worker(mutex, value)
  sync.mxLock(mutex)
  -- critical section
  sync.mxUnlock(mutex)
  OK
```

## Complete API index

The table below is the complete public native surface currently registered for
`sync`. The sections that follow explain each primitive family, its ownership
contract, scheduling behavior, failure handling and examples.

| Function family | Calls | Purpose |
|---|---|---|
| Mutex (`mx`) | `sync.mxCreate()`, `sync.mxLock(id)`, `sync.mxUnlock(id)`, `sync.mxState(id)`, `sync.mxRecover(id)`, `sync.mxClose(id)` | Non-reentrant exclusive lock with FIFO handoff and owner-failure recovery |
| Named Lock (`nl`) | `sync.nlLock(name)`, `sync.nlTryLock(name)`, `sync.nlUnlock(name)` | Runtime-wide exclusive lock addressed by a string name |
| Resource Lock (`rl`) | `sync.rlCreate()`, `sync.rlLock(id, namespace, keys)`, `sync.rlTryLock(id, namespace, keys)`, `sync.rlUnlock(id, namespace, keys)`, `sync.rlIsLocked(id, namespace, key)`, `sync.rlHasLock(id, namespace, key)`, `sync.rlClose(id)` | Atomic acquisition and partial release of namespace/key resource sets |
| Read/Write Lock (`rw`) | `sync.rwCreate()`, `sync.rwReadLock(id)`, `sync.rwTryReadLock(id)`, `sync.rwReadUnlock(id)`, `sync.rwWriteLock(id)`, `sync.rwTryWriteLock(id)`, `sync.rwWriteUnlock(id)`, `sync.rwState(id)`, `sync.rwRecover(id)`, `sync.rwClose(id)` | Shared readers or one exclusive writer, with FIFO scheduling and poison recovery |
| WaitGroup (`wg`) | `sync.wgCreate()`, `sync.wgAdd(id, taskIds)`, `sync.wgClose(id)`, `sync.wgWait(id)` | Wait for a registered fixed set of tasks to become terminal |
| Once (`oc`) | `sync.ocCreate()`, `sync.ocRun(id, #initializer)`, `sync.ocClose(id)` | Run one successful initializer once per handle; failed initialization may be retried |
| Atomic (`at`) | `sync.atCreate(value)`, `sync.atLoad(id)`, `sync.atStore(id, value)`, `sync.atAdd(id, delta)`, `sync.atExchange(id, value)`, `sync.atCompareExchange(id, expected, desired)`, `sync.atClose(id)` | Runtime-owned sequentially consistent signed 64-bit atomic values |
| Barrier (`br`) | `sync.brCreate(taskIds)`, `sync.brWait(id)`, `sync.brGen(id)`, `sync.brState(id)`, `sync.brClose(id)` | Fixed-cohort reusable rendezvous with permanent BROKEN state on participant loss |

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `sync.mxCreate()` | None | NUMBER — runtime-local Mutex ID | Creates an unlocked, non-reentrant mutex |
| `sync.mxLock(mutexId)` | Positive whole Mutex ID | BOOL — `true` | Acquires the mutex; if contended, suspends the current task and retries the same native instruction after FIFO ownership handoff |
| `sync.mxUnlock(mutexId)` | Mutex ID | BOOL — `true` | Releases a mutex owned by the current task and transfers ownership directly to the oldest valid waiter |
| `sync.mxState(mutexId)` | Mutex ID | STRING | Returns `UNLOCKED`, `LOCKED`, `POISONED`, or `RECOVERING` |
| `sync.mxRecover(mutexId)` | Mutex ID | BOOL — `true` | Marks a poisoned mutex, currently owned by this task, as repaired; must be called before unlocking it |
| `sync.mxClose(mutexId)` | Mutex ID | BOOL — `true` | Closes an unlocked mutex with no waiters and no references held by other tasks |

## Scheduling, ownership and fairness

Mutex ownership belongs to a FlatL task ID, not to an OS worker thread. A
contended `mxLock()` moves the task to `WAITING` through the runtime scheduler;
it never blocks a native worker thread. When the owner unlocks, the runtime
hands ownership directly to the oldest valid waiter before allowing a new
caller to acquire the mutex. This prevents barging. The VM retries the same
`mxLock()` native instruction after wakeup; the operation is not considered
complete before ownership has been granted.

Mutexes are non-reentrant. A task attempting to lock a mutex it already owns
fails deterministically. Unlock by a non-owner, closing a locked mutex, or
closing a mutex referenced by another live task also fails. A task may own
more than one mutex, but applications should establish a consistent lock order
to avoid deadlocks. Wait-cycle detection includes mutex ownership dependencies.

Direct numeric Mutex IDs passed to `task.spawn()` are conservatively retained
as task references until that child reaches a terminal state. The creating
task and the first task to use a Mutex also register as references. A Mutex
cannot be closed while another task retains a reference. As with Channel IDs,
only direct numeric spawn arguments are recognized; IDs nested inside LISTs
or OBJECTs are not scanned automatically.

## Owner failure and recovery

If a task completes, fails, panics, or is cancelled while still owning a mutex,
the runtime releases ownership, marks the mutex `POISONED`, and hands it to
the next FIFO waiter if one exists. The new owner must inspect `mxState()`.
When it returns `POISONED`, the task owns the mutex but the protected data may
be inconsistent. The task must repair that data and call `mxRecover()` before
`mxUnlock()`. A recovered mutex reports `RECOVERING` until it is unlocked;
unlocking then returns it to `UNLOCKED`. If a recovery owner terminates before
recovery/unlock, the mutex remains poisoned.

The mutex registry is local to one FlatL runtime. It does not coordinate
separate processes or machines. Channel transaction locks remain separate:
`channel.lock/unlock/revert` protects Channel snapshot/commit/revert semantics,
whereas `sync.mx*` protects a general critical section and does not make
VM-local variables shared. Shared mutable data still requires a shared runtime
resource such as Channel.

## Platform behavior

Cooperative execution and FLEditor WASM use the same semantics without native
threads. Native hosts may run task VMs on a worker pool; contended mutex waits
still suspend tasks rather than parking worker threads. The `sync` native
module is thread-safe because all registry state transitions are serialized
by the owning runtime scheduler mutex.

## Named Locks (`nl`)

Named Locks coordinate independent FlatL tasks by a string name. They do not
require a numeric handle or explicit create/close operation: the first
acquisition creates the runtime registry entry, and the entry is reclaimed
after its owner and waiter queue become empty.

```flat
use native task
use native sync

#main
  first = task.spawn(#worker, 'cache:rebuild')
  second = task.spawn(#worker, 'cache:rebuild')
  task.wait(first)
  task.wait(second)
  OK

#worker(name)
  sync.nlLock(name)
  -- exclusive work for this logical resource
  sync.nlUnlock(name)
  OK
```

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `sync.nlLock(name)` | Non-empty string, at most 255 bytes | BOOL — `true` | Acquires the named lock; if contended, suspends the current task and retries the same native instruction after FIFO ownership handoff |
| `sync.nlTryLock(name)` | Non-empty string, at most 255 bytes | BOOL | Acquires immediately and returns `true`, or returns `false` when another task owns the name; it never waits |
| `sync.nlUnlock(name)` | Name owned by current task | BOOL — `true` | Releases the named lock and transfers ownership to the oldest valid waiter |

Names are compared byte-for-byte and case-sensitively. Thus `cache:rebuild`
and `Cache:rebuild` identify different locks. The registry is shared by every
VM and native worker in one `FlatRuntime`; it does not coordinate separate
runtimes, processes or machines.

Ownership belongs to a FlatL task ID, never to an OS worker thread. A contended
`nlLock()` records a wait-graph edge to the current owner, queues FIFO and
suspends the FlatL task through the scheduler. It never parks the worker OS
thread. Unlock performs direct ownership handoff under `scheduler_mutex`,
preventing a new caller from bypassing queued waiters. The VM retries the
original native instruction after handoff. `nlTryLock()` returns `false`
without queueing or changing ownership when the name is busy.

Named Locks are non-reentrant. A task attempting to acquire a name it already
owns fails deterministically; `nlUnlock()` by a non-owner also fails. Waiting
for a busy Named Lock while holding a Channel transaction is rejected, matching
the scheduler's existing no-suspend-with-Channel-transaction invariant.

When a task completes, fails, panics or is cancelled while owning a Named
Lock, runtime cleanup releases it and wakes the next FIFO waiter. Named Locks
do not implement Mutex-style poison/recovery because the runtime has no
knowledge of the application data associated with an advisory name. Programs
must therefore ensure that partially completed work is safe to retry. Waiter
cancellation removes the waiter without disturbing the current owner. Names
with no owner or waiters are reclaimed automatically; there is no `nlCreate`
or `nlClose`.

The initial API has no timeout parameter. Timed acquisition can be considered
later using scheduler-managed deadlines without changing the core name/ownership
model. See [Plan 143](../../plans/143_SYNC_NAMED_LOCKS_IMPLEMENTATION.md).

## Resource Locks (`rl`)

Resource Locks reserve one or more logical resources identified by a namespace
and a typed key. Unlike Named Locks, they use a runtime-owned numeric handle so
multiple tasks can share one resource-lock registry explicitly. The key
identity is the pair `(namespace, key)`: `('product', 101)` and
`('order', 101)` are distinct resources, and numeric `101` differs from string
`'101'`.

```flat
use native task
use native sync

#main
  locks = sync.rlCreate()
  first = task.spawn(#worker, locks, [101, 102])
  second = task.spawn(#worker, locks, [102, 103])
  task.wait(first)
  task.wait(second)
  sync.rlClose(locks)
  OK

#worker(locks, productIds)
  sync.rlLock(locks, 'product', productIds)
  -- The complete product ID set is reserved here.
  sync.rlUnlock(locks, 'product', productIds)
  OK
```

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `sync.rlCreate()` | None | NUMBER — runtime-local Resource Lock ID | Creates an empty resource-lock registry handle |
| `sync.rlLock(lockId, namespace, keys)` | Handle, non-empty namespace string, non-empty LIST of numeric/string keys | BOOL — `true` | Atomically acquires every requested resource; if any key conflicts, acquires none and suspends the task until the complete set can be handed off |
| `sync.rlTryLock(lockId, namespace, keys)` | Same as `rlLock` | BOOL | Atomically acquires the complete set or returns `false` without waiting or reserving any subset |
| `sync.rlUnlock(lockId, namespace, keys)` | Handle, namespace and a non-empty LIST of keys owned by the current task | BOOL — `true` | Atomically releases the requested subset; all listed keys must be owned by the caller |
| `sync.rlIsLocked(lockId, namespace, key)` | Handle, namespace and one numeric/string key | BOOL | Read-only snapshot: `true` if any task currently owns the resource |
| `sync.rlHasLock(lockId, namespace, key)` | Handle, namespace and one numeric/string key | BOOL | Read-only snapshot: `true` only if the calling task currently owns the resource |
| `sync.rlClose(lockId)` | Handle | BOOL — `true` | Closes an empty registry handle with no waiters and no references held by other live tasks |

Namespaces and string keys must be non-empty strings of at most 255 bytes and
must not contain NUL bytes. Numeric keys must be finite numbers. Key type is
preserved, so numeric `101` and string `'101'` are different. String keys are
copied into temporary owned storage for the duration of each lock operation;
callers do not need to preserve the lifetime of parsed string expressions.
Duplicate keys in a single request are rejected. The order of keys does not
affect set identity.

Acquisition is all-or-nothing. For example, if Task A owns
`product:101`, Task B requesting `[101, 102]` owns neither key while it waits;
Task C may still acquire a disjoint key such as `product:200`. Fairness is FIFO
among overlapping requests: a later request cannot barge onto a key reserved
by an earlier queued request, but an unrelated disjoint request may proceed.
`rlTryLock()` observes the same fairness rule and returns `false` if it would
bypass an earlier conflicting waiter.

A task may acquire disjoint keys incrementally under the same handle, but it
cannot recursively acquire a key it already owns. `rlUnlock()` supports
partial release. Validation is performed for the complete unlock list before
any key is released, so a list containing a key not owned by the caller fails
without partially unlocking the other keys.

`rlIsLocked()` and `rlHasLock()` are instantaneous read-only snapshots. They
do not acquire, reserve, or wait for a resource, and their result may become
stale immediately after the call if another task changes ownership. Use
`rlTryLock()` or `rlLock()` when correctness depends on acquiring the resource;
do not use a probe as a check-then-lock synchronization pattern.

Resource Lock PANIC diagnostics distinguish invalid handles and namespaces,
invalid key lists and individual keys, duplicate keys, recursive acquisition,
non-owner unlock, busy/referenced close, deadlock and waiting while a Channel
transaction is open. Representative identifiers include
`sync.rl.handle.invalid`, `sync.rl.namespace.invalid`, `sync.rl.keys.invalid`,
`sync.rl.key.invalid`, `sync.rl.key.duplicate`, `sync.rl.lock.recursive`,
`sync.rl.unlock.not-owner`, `sync.rl.close.busy`,
`sync.rl.close.referenced`, `sync.rl.deadlock` and
`sync.rl.wait.channel-transaction`.

Ownership belongs to FlatL task IDs, not worker-thread IDs. A handle is
runtime-owned and can be passed as a normal numeric `task.spawn()` argument.
The runtime retains references for the creator and tasks that receive/use the
handle; `rlClose()` is rejected while another live task retains a reference,
while any key is owned, or while waiters remain. Task completion, FAIL, PANIC
or cancellation removes its wait request and automatically releases every
resource it owns. Resource Locks do not become POISONED because the runtime
cannot infer the consistency of application data protected by a logical key.

Contended acquisition suspends the FlatL task through the scheduler and never
blocks a native worker thread. The wait graph tracks all current resource-owner
dependencies for a multi-key request. Waiting while holding a Channel
transaction is rejected, preserving the runtime's no-suspend-with-open-Channel-
transaction invariant. The registry is local to one FlatRuntime; it is not a
distributed lock service. The initial API has no timeout argument.

See [Plan 144](../../plans/144_SYNC_RESOURCE_LOCKS_IMPLEMENTATION.md) for the
implementation record and validation.


## Read/Write Lock (`rw`)

A runtime-owned Read/Write Lock permits concurrent readers or one exclusive
writer. Handles are positive runtime-local numeric IDs and can be passed to
child tasks as direct numeric `task.spawn()` arguments.

```flat
use native task
use native sync

#main
  lock = sync.rwCreate()
  reader_a = task.spawn(#reader, lock)
  reader_b = task.spawn(#reader, lock)
  task.wait(reader_a)
  task.wait(reader_b)
  sync.rwWriteLock(lock)
  -- exclusive section
  sync.rwWriteUnlock(lock)
  sync.rwClose(lock)
  OK

#reader(lock)
  sync.rwReadLock(lock)
  -- shared read section
  sync.rwReadUnlock(lock)
  OK
```

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `sync.rwCreate()` | None | NUMBER — RWLock ID | Creates an unlocked RWLock and registers the creating task as a handle user |
| `sync.rwReadLock(id)` | RWLock ID | BOOL — `true` | Acquires shared ownership; a contended task suspends and retries after handoff |
| `sync.rwTryReadLock(id)` | RWLock ID | BOOL | Acquires immediately or returns `false`; never waits or bypasses queued blockers |
| `sync.rwReadUnlock(id)` | RWLock ID owned for reading by current task | BOOL — `true` | Releases this task's read ownership |
| `sync.rwWriteLock(id)` | RWLock ID | BOOL — `true` | Acquires exclusive ownership; a contended task suspends and retries after handoff |
| `sync.rwTryWriteLock(id)` | RWLock ID | BOOL | Acquires immediately or returns `false`; never waits or bypasses queued blockers |
| `sync.rwWriteUnlock(id)` | RWLock ID owned for writing by current task | BOOL — `true` | Releases exclusive ownership; a recovery unlock also clears poison |
| `sync.rwState(id)` | RWLock ID | STRING | Returns `UNLOCKED`, `READERS`, `WRITER`, `POISONED`, or `RECOVERING` |
| `sync.rwRecover(id)` | RWLock ID exclusively owned by current task in recovery | BOOL — `true` | Confirms that the caller has repaired data protected by a poisoned lock; `rwWriteUnlock()` commits recovery |
| `sync.rwClose(id)` | RWLock ID | BOOL — `true` | Closes an idle lock when no other live task retains its handle |

### Ownership, fairness and lifecycle

- Multiple distinct tasks may hold a read lock concurrently. A write lock is
  exclusive. A task cannot recursively acquire the same lock, and read-to-write
  upgrade and write-to-read downgrade are unsupported.
- One FIFO waiter queue is used. When the lock becomes idle, a writer at the
  head is granted alone; a contiguous run of readers at the head is granted
  together. Later readers cannot bypass a queued writer. Try operations obey
  the same queue policy and return `false` rather than barging.
- Ownership belongs to FlatL task IDs, not native worker threads. Contention
  suspends the FlatL task through the scheduler and does not park a worker OS
  thread. The same semantics are used by cooperative execution and the
  single-thread Emscripten synchronization shim.
- A task that terminates while holding a read lock releases its ownership
  automatically. A task that terminates while holding a write lock poisons the
  lock because protected data may be inconsistent, even if the task returned
  `OK`. New readers are rejected while poisoned.
- A writer can acquire an idle poisoned lock as the exclusive recovery owner.
  It inspects/repairs the protected data, calls `rwRecover()`, then calls
  `rwWriteUnlock()`. The state is `RECOVERING` until that unlock commits the
  recovery. If the recovery owner terminates before unlocking, the lock remains
  poisoned.
- `rwClose()` fails while any owner or waiter exists, or while another live
  task retains a handle reference. The creator and tasks that use a lock are
  registered as users. A direct numeric RWLock ID passed to `task.spawn()` is
  retained by that child immediately, even before its first RWLock operation;
  the reference is released when the child completes, fails, is cancelled or
  is explicitly destroyed. IDs nested inside LISTs or OBJECTs are not scanned.
- A blocking lock request while the current task owns a Channel transaction is
  rejected rather than suspending with that transaction open. Wait-cycle
  detection includes every active reader that blocks a writer and the FIFO
  predecessors that prevent a grant.
- RWLocks are local to one `FlatRuntime`; they do not coordinate processes,
  machines or separate runtime instances. Runtime destruction frees remaining
  lock records, readers, waiters and task references.

Important PANIC identifiers include `sync.rw.handle.invalid`,
`sync.rw.lock.recursive`, `sync.rw.unlock.not-owner`, `sync.rw.close.busy`,
`sync.rw.deadlock`, `sync.rw.wait.channel-transaction`,
`sync.rw.poisoned`, `sync.rw.recover.busy`, `sync.rwCreate.context`,
`sync.rwCreate.failed`, `sync.rwState.args` and `sync.rwState.failed`.
Argument diagnostics use operation-specific names such as
`sync.rwReadLock.args`, `sync.rwTryWriteLock.args` and `sync.rwClose.args`.

See [Plan 150](../../plans/150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md) for the
approved RWLock and Barrier design and implementation record.

## WaitGroup (`wg`)

A WaitGroup tracks a fixed set of task IDs in one runtime. It is not a manual
counter: the runtime observes each registered task and records its terminal
outcome automatically.

```text
sync.wgCreate() -> waitGroupId
sync.wgAdd(waitGroupId, taskIdsList)
sync.wgClose(waitGroupId)
sync.wgWait(waitGroupId) -> summary
```

- `wgCreate()` creates an empty runtime-owned group.
- `wgAdd()` atomically registers one or more existing task IDs. A task may
  appear only once in a group, including across separate Add calls. A task
  that is already terminal is recorded immediately. The initial API accepts a
  non-empty list of at most 4096 task IDs.
- `wgClose()` seals registration. Further Add calls and a second Close are
  rejected with PANIC.
- `wgWait()` is valid only after Close. It suspends the calling task through
  the scheduler until every registered task is terminal. Multiple concurrent
  waiters are supported. Waiting while holding an open Channel transaction is
  rejected, and a task cannot wait on a group containing itself.
- Empty, closed groups complete immediately. Close never cancels registered
  tasks. There is no `wgDone()` counter API.

`wgWait()` returns a summary object with numeric fields:

| Field | Meaning |
|-------|---------|
| `total` | Number of registered task IDs |
| `completed` | Tasks that ended with `FLAT_TASK_COMPLETED` |
| `failed` | Tasks that ended with `FLAT_TASK_FAILED`, including PANIC |
| `cancelled` | Tasks that ended with `FLAT_TASK_CANCELLED` |
| `panicked` | Subset of `failed` whose termination was PANIC |

For per-task exit code, termination and diagnostic, retain the task IDs and
use `task.result(taskId)` after the WaitGroup completes. The WaitGroup stores
terminal summaries rather than owning task records. Concurrent waiters receive
the same summary; after the final waiter returns, the group is reclaimed. A
completed group that is never waited remains until runtime teardown.

Important PANIC identifiers include `sync.wg.handle.invalid`,
`sync.wg.task.invalid`, `sync.wg.task.duplicate`, `sync.wg.tasks.invalid`,
`sync.wg.add.closed`, `sync.wg.close.already-closed`,
`sync.wg.wait.not-closed`, `sync.wg.wait.self`, `sync.wg.deadlock` and
`sync.wg.wait.channel-transaction`.

Task completion, FAIL, PANIC and cancellation are recorded exactly once.
Waiters are woken only after the entire closed group reaches zero remaining
tasks. Cancellation removes a waiter from the WaitGroup queue without
cancelling the other registered tasks.

See [Plan 145](../../plans/145_SYNC_WAIT_GROUP_IMPLEMENTATION.md) for the
implementation record and validation.

## Once (`oc`)

Once coordinates one-time initialization across tasks in a single runtime. It
runs a bytecode block in the winning task's VM; the block can suspend through
normal scheduler-aware operations without blocking a native worker thread.

```text
sync.ocCreate() -> onceId
sync.ocRun(onceId, #initializer)
sync.ocClose(onceId)
```

- `ocCreate()` creates a runtime-owned Once handle in the `UNSTARTED` state.
- `ocRun()` atomically claims an `UNSTARTED` handle and calls the named block
  in the current task. The initializer executes in that task's VM context.
  The block should return normally with `next` or `return`.
- If another task owns initialization, `ocRun()` suspends the caller through
  the runtime scheduler and retries after the owner reaches a terminal result.
  If initialization is already `DONE`, `ocRun()` returns immediately without
  calling the block.
- Normal return from the initializer publishes `DONE`; every current and
  future caller then returns without re-running it. `ocRun()` returns `true`
  when the call completes, including when another task initialized the handle.
- `FAIL`, `PANIC`, VM failure or cancellation of the owner releases ownership
  and returns the state to `UNSTARTED`. A later caller may retry. Side effects
  performed before a failed initializer are not rolled back.
- Recursive `ocRun()` by the current initializer owner is rejected with
  `sync.oc.run.recursive`. Wait-cycle detection applies to contended calls.
  `ocRun()` is rejected while the caller owns an open Channel transaction
  unless the handle is already DONE, because the initializer block may itself
  suspend.
- If the initializer terminates its task with `OK`, that task completion counts
  as successful initialization. Because `OK` terminates the task, it does not
  return to the `ocRun()` caller.
- `ocClose()` closes a handle that is not `RUNNING` and has no current waiters.
  Close is rejected while initialization or waiter resumption is active. The
  caller is responsible for closing only after no other task can start using
  the handle.

The runtime state machine is `UNSTARTED -> RUNNING -> DONE` on success and
`RUNNING -> UNSTARTED` on owner failure/cancellation. The native-to-VM
continuation stores the initializer block in the VM call stack, so a yield
inside the block preserves the pending return. The VM calls back into the
runtime only when that frame returns normally; terminal task cleanup handles
FAIL, PANIC and cancellation. This avoids a user-managed begin/done pair that
could leave a Once handle stuck in `RUNNING`.

Important PANIC identifiers include `sync.oc.handle.invalid`,
`sync.ocRun.args`, `sync.ocRun.block.invalid`, `sync.oc.run.recursive`,
`sync.oc.channel-transaction`, `sync.oc.deadlock`, `sync.oc.closed`,
`sync.oc.close.running`, `sync.oc.close.waiters` and `sync.oc.complete`.

See [Plan 146](../../plans/146_SYNC_ONCE_IMPLEMENTATION.md) for the
implementation record and validation.

## Atomic (`at`)

Atomic values provide a runtime-owned signed 64-bit integer that can be read
and modified safely by multiple FlatL tasks, including tasks running on
different native worker threads. Handles are runtime-local opaque IDs and may
be passed to child tasks. Atomic values do not make ordinary VM-local
variables shared.

```text
sync.atCreate(initialValue) -> atomicId
sync.atLoad(atomicId) -> s64
sync.atStore(atomicId, value) -> BOOL
sync.atAdd(atomicId, delta) -> s64  # new value
sync.atExchange(atomicId, value) -> s64  # previous value
sync.atCompareExchange(atomicId, expected, desired) -> BOOL
sync.atClose(atomicId) -> BOOL
```

- Values and operands must be whole signed/unsigned integer values that fit
  the signed 64-bit range. Use explicit FlatL integer suffixes such as
  `0:s64` and `1:s64`; untyped numeric literals are `f64` and are rejected.
  Unsigned values above `INT64_MAX`, decimals, BOOL, strings and collections
  are rejected. The atomic value itself always has signed `s64` semantics.
- `atLoad` returns the current value. `atStore` replaces it and returns
  `true`. `atAdd` atomically adds the delta and returns the new value.
  `atExchange` replaces the value and returns the previous value.
- `atCompareExchange` compares against `expected`; when equal it stores
  `desired` and returns `true`, otherwise it leaves the value unchanged and
  returns `false`. It is a strong compare-exchange (no spurious failure).
- Addition is checked. An operation that would exceed `INT64_MIN` or
  `INT64_MAX` raises `sync.atAdd.overflow` and leaves the stored value
  unchanged. There is no wrapping or saturation.
- All operations have one sequentially consistent total order. The runtime
  scheduler mutex is the linearization point; operations are short and never
  suspend or block waiting for another task. This also supplies the required
  ordering between operations on different atomic handles.
- Handles are runtime-local and transferable between tasks. There is no
  ownership or wait queue. `atClose` removes a handle; callers must ensure no
  other task will use it afterwards. Use of a closed/unknown handle raises
  `sync.at.handle.invalid`. Runtime teardown releases all remaining handles.
- Atomic values are intended for counters, flags represented as integers and
  small shared numeric state. They do not provide atomic LIST/OBJECT/VCX
  mutation or a replacement for Channel transactions over multiple fields.

Important PANIC identifiers include `sync.atCreate.args`,
`sync.atLoad.args`, `sync.atStore.args`, `sync.atAdd.args`,
`sync.atAdd.overflow`, `sync.atExchange.args`,
`sync.atCompareExchange.args`, `sync.atClose.args` and
`sync.at.handle.invalid`.

See [Plan 147](../../plans/147_SYNC_ATOMIC_IMPLEMENTATION.md) for the
implementation record and focused validation.

## Barrier (`br`) — initial scheduler API

The first public Barrier stage exposes a fixed-cohort reusable rendezvous:

```flat
use native task
use native sync
use native channel

#main
  shared = channel.create()
  first = task.spawn(#worker, shared)
  second = task.spawn(#worker, shared)
  barrier = sync.brCreate([first, second])
  channel.set(shared, 'barrier', barrier)
  task.wait(first)
  task.wait(second)
  OK

#worker(shared)
  task.sleep(5)
  barrier = channel.var(shared, 'barrier')
  first_generation = sync.brWait(barrier)
  second_generation = sync.brWait(barrier)
  OK
```

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `sync.brCreate(participantTaskIds)` | Non-empty LIST of unique positive task IDs (maximum 4096) | NUMBER — runtime-local Barrier ID | Creates a fixed participant cohort. Every participant must already exist and must not be terminal. |
| `sync.brWait(barrierId)` | Positive whole Barrier ID | BOOL | Returns `true` when the current generation completes; returns `false` if the Barrier is permanently BROKEN. A contended call suspends the task and retries the same native instruction after scheduler wakeup. |
| `sync.brGen(barrierId)` | Positive whole Barrier ID | NUMBER | Returns the zero-based current generation. It is readable by participants and non-participant observers. |
| `sync.brState(barrierId)` | Positive whole Barrier ID | STRING | Returns `ACTIVE` or `BROKEN`; it is readable by participants and non-participant observers. |
| `sync.brClose(barrierId)` | Positive whole Barrier ID | BOOL | Closes a permanently BROKEN barrier after all waiters have left and no other live task retains a handle reference. It rejects an ACTIVE or still-referenced barrier with `sync.br.close-busy`. |

Only registered participants may call `brWait()`. Each participant may arrive once per generation. The final arrival advances the generation and wakes the parked participants through the runtime ready queue. The Barrier is reusable without a reset operation.

If a participant becomes terminal before the current generation completes, the Barrier becomes permanently BROKEN and all parked participants are woken; their `brWait()` calls return `false`. A generation that completed before a later participant terminal event retains its successful result for waiters that have not yet resumed.

The runtime serializes Barrier state transitions under its scheduler mutex. The typed wait graph includes live Barrier-generation vertices: arrived participants point to the generation, and the generation points to participants that have not arrived. A proposed arrival is rejected with `sync.br.deadlock` if it closes a real dependency cycle. `brGen()` and `brState()` are read-only and available to non-participant observers.

The runtime tracks live Barrier handle references. Every registered cohort participant retains a reference from `brCreate()` until that task reaches a terminal state; a task that receives an existing Barrier ID as a `task.spawn()` argument also retains a reference. Calling `brWait()`, `brGen()`, or `brState()` registers the caller as a user. Task completion, failure, PANIC, cancellation, and spawn rollback release the task's references. `brClose()` is accepted only for a permanently BROKEN barrier, after all parked waiters have left, and when the caller is the only remaining live user. This prevents a coordinator from freeing a BROKEN handle while a registered participant has not yet arrived or while another task may still inspect it. Runtime teardown always reclaims remaining Barrier handles. The handle is not an OS synchronization primitive and does not block a native worker thread.

## Runnable parallel-processing example

The curated example [`examples/advanced/sync/parallel_processing.fl`](../../examples/advanced/sync/parallel_processing.fl) splits twenty work items across four FlatL tasks. Each task processes five items, yields between items, and increments a shared runtime-owned Atomic counter. A closed WaitGroup joins the four task IDs before the main task reads the final count. The expected result is four completed workers and twenty processed items.

Run it cooperatively or with native worker threads:

```sh
bin/flatl crun -r examples/advanced/sync/parallel_processing.fl
bin/flatl crun -r -t 4 examples/advanced/sync/parallel_processing.fl
bin/run_tests exs_sync -v -e
```

## Test suite

The synchronization primitives have a dedicated `sync` suite, separate from
the general runtime (`flvm`) suite:

```bash
bin/run_tests sync -v
bin/run_tests sync -v -e
```

Cases live under `test/cases/sync/`: `001_mutex`, `002_named_lock`,
`003_resource_lock`, `004_wait_group`, `005_once`, `006_atomic`,
`007_lifecycle`, `008_stress`, `009_wasm_cooperative`, `010_rwlock`,
`011_rwlock_cancel`, `012_rwlock_deadlock`, `013_rwlock_reader_batch`,
`014_rwlock_multi_reader_deadlock`, `015_rwlock_stress`,
`016_rwlock_wasm_cooperative`, `017_rwlock_spawn_reference`,
`018_rwlock_state_invalid_handle`, `019_barrier_wait_graph`,
`020_barrier_runtime_state`, `021_barrier_scheduler`, `022_barrier_probes_close`,
`023_barrier_panic_wake_all`, `024_barrier_cancel_waiter`, and
`025_barrier_close_active`, `026_barrier_stress_4`, `027_barrier_stress_8`,
`028_barrier_stress_16`, `029_barrier_multiple_cohorts`,
`030_barrier_rwlock_wait_chain`, `031_barrier_rwlock_real_cycle`,
`032_barrier_wasm_cooperative`, `033_barrier_close_live_participant`,
`176_runtime_mutex`,
`177_runtime_named_lock`, and `178_runtime_resource_lock`. The final three are
additional runtime integration checks for the Phase I lock primitives. The
Barrier tests cover the typed wait-graph foundation, isolated state machine, and public
`brCreate`/`brWait` scheduler rendezvous with two reusable generations in
cooperative and native worker-pool modes. `sync#022` covers observer probes, participant FAIL, BROKEN propagation and safe close; `sync#023` covers PANIC fan-out to multiple parked waiters; `sync#024` covers cancellation of a participant parked in `brWait` under the native worker-pool; `sync#025` proves an ACTIVE `brClose` failure is non-mutating and reports `sync.br.close-busy`. The suite is extended as new `sync` primitives are implemented.


## Cross-primitive lifecycle integration

`sync[7]` exercises the Phase I primitives together in one runtime. It checks
that numeric handles allocated by Mutex, Resource Lock, WaitGroup, Once and
Atomic share one collision-free runtime-local ID sequence; Named Locks remain
name-addressed. The test composes Mutex, Resource Lock and Named Lock critical
sections with a task registered in a WaitGroup, a shared Once initializer and
an Atomic counter. It runs in both cooperative and native worker-pool modes.

Once, Atomic and WaitGroup registries are runtime-owned and are reclaimed by
`flat_runtime_destroy()`, including when the host uses the direct runtime API
rather than `flat_runtime_run_scheduled()`. Explicit Close remains useful for
early release, but is not required solely to make runtime teardown safe.
Mutex and Resource Lock retain their explicit close/reference rules; Named
Lock entries disappear after their owners and waiters leave. Channel
transactions remain a separate snapshot/commit/revert mechanism and are not
substituted by these public synchronization primitives.


## Stress and single-thread portability checks

`sync#008` runs four contending child tasks through Mutex, Resource Lock and
Named Lock while coordinating them with WaitGroup, Once and Atomic. It repeats
both cooperative and native worker-pool runtime creation/execution/teardown
five times. The C harness accepts `FLAT_SYNC_STRESS_ROUNDS` (1–100) for longer
manual runs. `sync#009` compiles the runtime with the `__EMSCRIPTEN__`
single-thread synchronization shim and executes the same mixed primitive
program without pthread linkage. This validates the no-pthreads code branch;
it is not a substitute for an actual Emscripten WASM build or browser run.

Archive 551 also records focused ASan+UBSan (ten rounds per mode) and TSan
(five rounds per mode) runs. See [Plan 149](../../plans/149_SYNC_STRESS_SANITIZER_PORTABILITY.md).


## Phase I completion and Phase II design

Phase I is complete: the nine `sync` integration cases pass, the focused
Resource Lock regression and matching FLVM harness pass, sanitizer and
no-pthreads shim checks are recorded in Plan 149, and the user confirmed the
FLEditor WASM build plus successful browser execution of `resource_lock.fl`
and `sync_lifecycle.fl`.

Phase II is specified in [Plan 150](../../plans/150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md).
The `sync.rw*` API is registered and its runtime supports uncontended
ownership plus scheduler-aware FIFO contention and reader-batch handoff. When
a task terminates while holding a read lock, its read ownership is released
automatically. When a task terminates while holding a write lock, the ownership
is released and the lock becomes `POISONED`; callers must explicitly invoke
`sync.rwRecover()` after deciding the protected data is consistent. Waiter and
pre-resume handoff cleanup are also performed on task termination/cancellation.

`sync#010` exercises simultaneous readers, writer-before-later-reader FIFO,
nonblocking try operations, abandoned-owner cleanup and poison recovery in both
cooperative and worker-pool modes. `sync#011` uses the worker pool to cancel a
queued writer and to cancel an active reader while a writer waits; it verifies
that the waiter is removed in the first case and that the second case releases
read ownership and completes the writer handoff. `sync#012` creates a circular
wait dependency between two writer tasks holding separate RWLocks; the wait graph
rejects one acquisition with `sync.rw.deadlock`, allowing the other task to
finish and both handles to close. The case runs in cooperative and native
worker-pool modes. `sync#013` queues two readers behind a writer and uses an
Atomic rendezvous while both readers hold the lock: neither reader can finish
until both have entered. This verifies contiguous reader-batch handoff in both
cooperative and native worker-pool modes, rather than merely checking that the
readers eventually complete one at a time. `sync#014` creates two simultaneous readers, makes the
non-head reader wait for a gate held by a writer, and then has that writer
request exclusive access to the shared RWLock. The runtime must inspect every
active reader blocker and reject the writer with `sync.rw.deadlock`; the other
reader and the unblocked reader must complete. This scenario runs in both
cooperative and native worker-pool modes and was repeated 25 times. `sync#015` starts twelve readers
and one writer against the same lock, checks the exact Atomic operation count,
and repeats runtime creation, cooperative/worker-pool execution, and teardown
for ten rounds per mode. The stress case also explicitly destroys its Channel
and checks `flat_runtime_destroy()` rather than silently ignoring teardown
failure.

The stress investigation exposed a scheduler wake-filter omission: generic
task-completion wakeup could mistake an RWLock wait-graph edge (`waiting_on`)
for a `task.wait()` dependency and wake the RWLock waiter before lock handoff.
The generic task-wait wake path now excludes tasks with `waiting_rw_lock` set;
RWLock waiters are woken only by RWLock handoff/cleanup. `sync#015` exercises
this path under native worker-pool contention.

Focused ASan+UBSan (with leak detection) and TSan builds of the RWLock stress
harness both pass. The stress harness ran ten rounds in each scheduler mode;
the normal executable was also run ten additional times (100 rounds per mode
across those invocations). `sync#016` compiles the RWLock stress program through the
`__EMSCRIPTEN__` single-thread synchronization shim without pthread linkage. It
checks twelve readers, one writer, the exact thirteen-operation Atomic total,
and runtime teardown. The focused case passes, as do `sync[10-16]` (7/7). This
is a host-compiler branch/contract test, not an actual Emscripten WASM build or
browser run; `emcc` is unavailable in the current validation environment.

The remaining RWLock gate is the final API/lifecycle/documentation audit and,
when an Emscripten toolchain is available, a real WASM build/browser run.
`sync.br` Barrier now has its initial public `brCreate`/`brWait` scheduler
implementation (Archive 571). Read-only probes `brGen`/`brState`, explicit
close semantics, broader failure/cancellation tests, and sanitizer stress remain
follow-up work.


## Barrier probes and close — Archive 572

Archive 572 exposes `sync.brGen(barrierId)`, `sync.brState(barrierId)`, and
`sync.brClose(barrierId)`. Generation is zero-based. State is `ACTIVE` or
`BROKEN`, and both probes are available to non-participant observers.
`brClose` currently accepts only a BROKEN barrier with no remaining parked
waiters; ACTIVE barriers are conservatively rejected with
`sync.br.close-busy` because the fixed live cohort may still retain usable
handles. Added `sync#022`, covering generation/state inspection, participant
FAIL causing permanent BROKEN, a parked participant resuming with `false`, and
successful close after waiter cleanup. Validation: `make -j2` PASS; `sync#022`
PASS; full `sync` suite 22/22 PASS; `make docs` PASS. Full FLVM and sanitizers
are not run for this archive.


## Barrier stress and multiple cohorts — Archive 574

Archive 574 adds multi-generation runtime stress at three cohort sizes. `sync#026` runs four participants through 40 generations (160 successful arrivals), `sync#027` runs eight participants through 30 generations (240 arrivals), and `sync#028` runs sixteen participants through 20 generations (320 arrivals). Each case creates five fresh runtimes in both cooperative and native worker-pool modes and verifies the final generation and exact Atomic arrival count.

`sync#029` exercises two independent two-participant Barriers, each completing two generations in a runtime that also owns Mutex, Resource Lock, RWLock, and Atomic primitives. The coordinator exercises the lock primitives after both cohorts have completed; this case does not claim simultaneous lock-wait/Barrier composition. The mixed-cohort case repeats five fresh runtimes in both scheduler modes. These cases provide functional stress and cross-primitive interoperability coverage; they do not replace sanitizer or actual Emscripten/browser validation.


## Barrier/RWLock wait-graph composition — Archive 575

Archive 575 resolves the mixed Barrier + contended RWLock wait-graph question
with two complementary deterministic cases. `sync#030` creates an acyclic
cross-cohort dependency chain: a participant waits at Barrier A, another task
waits for an RWLock held by a participant waiting at Barrier B, and the final
Barrier B participant completes that generation. The chain must be accepted
and complete; it runs ten fresh runtimes in cooperative and native worker-pool
modes.

`sync#031` constructs the corresponding real cycle: a Barrier participant
owns an RWLock while another cohort member is queued for that lock, then the
owner attempts `brWait`. The wait graph must reject the arrival with
`sync.br.deadlock`; the Barrier becomes BROKEN, the surviving waiter receives
recovery ownership for the poisoned RWLock, repairs/unlocks it, and observes
`brWait == false`. It also runs ten fresh runtimes in both scheduler modes.

These cases show that the Archive 574 diagnostic is correct for a genuine
cycle; the typed wait graph also accepts the acyclic cross-cohort chain. No
wait-graph implementation change was needed. Validation: `make -j2` PASS;
full `sync` suite 31/31 PASS; `make docs` PASS (84 sections). The full FLVM
suite and Barrier ASan/UBSan/TSan were not run.


## Barrier single-thread portability — Archive 576

`sync#032` compiles the Barrier runtime through the `__EMSCRIPTEN__`
single-thread synchronization shim without pthread linkage. Two fixed
participants complete two reusable generations, both participants verify
`brWait == true` for both rounds, the coordinator verifies generation 2, and
runtime teardown reclaims the still-ACTIVE Barrier. This is a host-compiler
shim/contract test; it is not an actual `emcc` WASM build or browser run.

## Practical example: resource locking

The runnable example `examples/advanced/sync/resource_locking.fl` models two
inventory updates whose product sets overlap on product `102`. Each worker
acquires its entire `[namespace, keys]` set with `sync.rlLock()` before
updating stock. The Resource Lock coordinates logical ownership of products;
a Channel transaction separately protects the shared stock values during
read/modify/write. The final values are `stock101=97`, `stock102=92`, and
`stock103=95`. The example is mirrored in the FLEditor examples catalog and
covered by `exs_sync#2`.
