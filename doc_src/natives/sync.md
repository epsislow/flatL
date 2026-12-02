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
