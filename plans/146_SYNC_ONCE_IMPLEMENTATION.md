# 146 — Sync Once (`oc`) implementation

## Status

Implemented in Archive 548. Stage 545 of
[Plan 141](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md).

## Public API

```text
sync.ocCreate() -> onceId
sync.ocRun(onceId, #initializer)
sync.ocClose(onceId)
```

Once handles are runtime-local opaque numeric IDs. The runtime owns the state;
FlatL code supplies the initializer block label.

## Native-to-VM continuation contract

`ocRun()` cannot invoke a bytecode block directly from C. The native therefore
uses a continuation request carried by `FlatTaskNativeBridge`:

1. The native validates the Once ID and resolves `#initializer` against the
   current bytecode block table.
2. The runtime atomically returns one of: already DONE, caller owns the
   initializer, or caller must wait/retry.
3. For the owner, the native requests a block call and carries the Once ID as
   an opaque continuation token.
4. The VM consumes that request after the native instruction, pushes a
   continuation-aware call frame, and transfers control to the initializer.
5. A normal `next`/`return` from that frame invokes the runtime completion
   callback before returning to the native caller's next instruction. The
   continuation frame remains in the persistent VM state across scheduler
   yields. Both standalone native calls and native calls used as assignment
   expressions are supported.
6. If the task terminates before normal return (FAIL, PANIC, VM failure or
   cancellation), runtime terminal cleanup resolves the owned Once: successful
   task completion publishes DONE; other terminal outcomes reset UNSTARTED.

This avoids a public begin/done pair and prevents an abandoned initializer
from leaving the state permanently RUNNING. An initializer ending with `OK`
terminates its task, and task completion is considered successful
initialization; it does not resume the caller.

## Runtime state and scheduling

- `UNSTARTED`: first caller atomically becomes owner and transitions to RUNNING.
- `RUNNING`: owner task ID is recorded. Other tasks are queued as waiters and
  moved to WAITING; no OS worker thread is parked.
- `DONE`: future calls return immediately without executing the block again.
- Normal continuation return transitions RUNNING to DONE and wakes waiters.
- Owner FAIL/PANIC/VM failure/cancellation transitions RUNNING to UNSTARTED and
  wakes waiters so one can retry. Partial external side effects are retained.
- Recursive entry by the owner is rejected. Wait-cycle detection uses the
  runtime task wait graph. `ocRun()` is rejected while the caller owns an open
  Channel transaction unless the handle is already DONE: the initializer is
  arbitrary VM code and may itself suspend.
- Waiter cancellation removes its waiter reference. Waiters already woken but
  not yet resumed retain a short-lived active reference so `ocClose()` cannot
  free the handle underneath them.
- `ocClose()` unlinks and frees only a non-RUNNING handle with no active
  waiters. The caller must ensure no other task can begin using the handle.
- Runtime teardown releases all remaining Once handles and waiter nodes.

## Diagnostics

Important PANIC identifiers:

- `sync.oc.handle.invalid`
- `sync.ocRun.args`, `sync.ocRun.block.invalid`
- `sync.oc.run.recursive`
- `sync.oc.channel-transaction`, `sync.oc.deadlock`
- `sync.oc.closed`
- `sync.oc.close.running`, `sync.oc.close.waiters`
- `sync.oc.complete`

## Tests and examples

`sync#005` lives in `test/cases/sync/005_once`. It covers:

- concurrent callers and exactly-once execution;
- a yielding initializer and continuation return;
- statement and assignment forms of `ocRun()`;
- cooperative and native worker-pool scheduling;
- FAIL retry and recursive-owner PANIC retry;
- owner cancellation while a waiter is queued, followed by successful retry;
- rejection while holding a Channel transaction;
- source and FLEditor examples.

## Validation

- `make -j2` — PASS.
- `bin/run_tests 'sync[5]' -v -e` — PASS.
- Full `sync` and FLVM suites were not run in this stage; they remain for the
  user's periodic full-suite validation.
