# Native `sync` — Mutex (`mx`)

The `sync` module exposes runtime-owned synchronization handles for FlatL tasks.
This first implementation stage provides the non-reentrant Mutex primitive.
Handles are positive numeric IDs owned by one `FlatRuntime`; they are not VM
resource IDs, VCX IDs, pointers or OS mutex handles. A mutex handle may be
passed to child tasks as a normal numeric argument to `task.spawn()`.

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
preserved, so numeric `101` and string `'101'` are different. Duplicate keys in
a single request are rejected. The order of keys does not affect set identity.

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

## Test suite

The synchronization primitives have a dedicated `sync` suite, separate from
the general runtime (`flvm`) suite:

```bash
bin/run_tests sync -v
bin/run_tests 'sync[1-5]' -v -e
```

Cases live under `test/cases/sync/`: `001_mutex`, `002_named_lock`, `003_resource_lock` and
`004_wait_group` and `005_once`. The suite is extended as new `sync`
primitives are implemented.
