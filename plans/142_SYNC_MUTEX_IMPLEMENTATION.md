# 142 — Scheduler-aware Mutex implementation

## Status

Stage 541 implementation checkpoint. The first public `sync` primitive is
implemented as a runtime-owned Mutex (`mx`). Named Locks, Resource Locks,
WaitGroup, Once, Atomic, Read/Write Lock and Barrier remain future stages.

## Public API

```text
sync.mxCreate() -> mutexId
sync.mxLock(mutexId)
sync.mxUnlock(mutexId)
sync.mxState(mutexId)
sync.mxRecover(mutexId)
sync.mxClose(mutexId)
```

`mxState` and `mxRecover` are included because the architecture requires an
explicit recovery path when an owner terminates while holding a mutex.

## Runtime model

- Handles are positive, exact IEEE-754 numeric IDs in a registry owned by one
  `FlatRuntime`; they are distinct from Channel IDs and VM-local resource IDs.
- Ownership belongs to a FlatL task ID, never to an OS worker thread.
- Registry transitions and waiter queues are protected by `scheduler_mutex`.
- A contended lock records a wait edge to the current owner, appends the task to
  a FIFO waiter queue, marks it `WAITING`, and requests VM retry/yield.
- Unlock transfers ownership directly to the oldest valid waiter before any
  new caller can acquire the mutex (no barging).
- The VM retries the same native instruction after handoff. A handoff marker
  distinguishes this retry from a forbidden recursive acquisition.
- Wait-cycle detection uses the existing task wait graph and the mutex owner
  dependency edge.
- Waiting while holding a Channel transaction is rejected, matching existing
  scheduler transaction rules.

## Ownership and lifetime

A mutex is kept alive while another task has a registered handle reference.
Direct numeric Mutex IDs passed to `task.spawn()` are conservatively pinned for
that child until terminal cleanup. The creator and the first sync operation register the
current task. `mxClose()` is rejected while locked, while waiters exist, or
while another task retains a reference; the calling task's own reference does
not prevent it from closing an otherwise idle mutex.

Task completion, failure/PANIC, cancellation and task destruction release task
references. Task terminal cleanup removes queued waiters. If a task exits while
owning a mutex, the mutex becomes poisoned and ownership is transferred to the
next waiter if one exists.

## Poison and recovery

The owner-death recovery sequence is explicit:

1. Owner terminates while holding the mutex.
2. Runtime releases ownership and marks the mutex `POISONED`.
3. The next waiter receives ownership through FIFO handoff.
4. The owner calls `mxState()` and observes `POISONED`.
5. It repairs the protected data and calls `mxRecover()`.
6. State becomes `RECOVERING`; `mxUnlock()` clears poison and returns to
   `UNLOCKED`.

Unlocking a poisoned mutex without recovery is rejected. If a recovery owner
terminates before recovery/unlock, the mutex remains poisoned.

## Tests

`sync#001` exercises:

- Cooperative contention and FIFO handoff under a deterministic queue order.
- Native worker-pool contention without blocking worker threads.
- Poisoning after owner failure and owner cancellation, explicit recovery, and healthy unlock.
- Rejection of non-owner unlock.
- Cancellation of both a queued waiter and a current owner, with poison recovery and waiter removal.
- Recursive acquisition, non-owner unlock, close-while-owned, and close-while-another-task-retains-a-reference rejection.
- Wait-cycle rejection for two tasks that acquire two mutexes in opposite order.
- One-shot scheduled-run teardown of an idle Mutex handle left open by script.
- Mutex handle references passed through `task.spawn()` and explicit close.
- Channel data protected by the Mutex, demonstrating that Mutex itself does
  not make VM-local data shared.

Run:

```bash
bin/run_tests 'sync[1]' -v -e
```

The final `sync#001` case (including owner cancellation and recovery) passed 20 consecutive runner invocations. The
focused task/Channel/worker regression selection
`flvm[22-29,39-44,101]` and `sync[1]` passed 16/16. An ASan/UBSan rebuild was attempted
but exceeded the available command execution limit before producing a test
binary; no sanitizer pass is claimed. TSAN and actual Emscripten linking remain
open. The prebuilt `docs/fleditor_site/wasm/flatl.js` and `flatl.wasm` in
this archive are inherited from the previous snapshot and do not contain the
new `sync` native; rebuild them with `make -f Makefile.wasm fleditor-wasm`
before running the new FLEditor example in the browser.

## Limitations

- Mutexes are local to one FlatL runtime; they are not distributed locks.
- No timed Mutex lock or try-lock is included in this stage.
- Applications must establish a consistent order when acquiring multiple
  mutexes to avoid deadlocks.
- Direct numeric task arguments are scanned for handle references; nested
  LIST/OBJECT handle values are not automatically discovered.
