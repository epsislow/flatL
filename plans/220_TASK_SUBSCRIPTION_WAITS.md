# 220 — Task subscription wait primitives

## Goal

Add cooperative synchronization for persistent `task.spawnFor()` subscriptions without changing their lifetime or dispatch semantics.

## Public API

```flatl
task.waitForStarted(sub, 'task.sub', count, timeoutMs?)
task.waitForCompleted(sub, 'task.sub', count, timeoutMs?)
task.waitForAll(sub, 'task.sub', timeoutMs?)
task.waitForIdle(sub, 'task.sub', idleMs, timeoutMs?)
```

All functions return BOOL: `true` when the requested condition is reached and `false` when the optional timeout expires. A timeout never cancels a handler, drops an event, or changes the subscription. Omitting `timeoutMs` means wait without a deadline; a timeout value of zero is treated as no maximum deadline.

## Semantics

- Counters are cumulative and scoped to one subscription.
- `waitForStarted` counts handler tasks when the scheduler first begins executing them, not when they are merely created or queued.
- `waitForCompleted` counts handler tasks only after they reach a terminal state, including failure or cancellation.
- `waitForAll` snapshots the subscription's accepted-delivery sequence on its first invocation. It waits until every delivery at or below that watermark is settled. Later publications do not extend the wait. Queue items discarded by subscription cancellation/close or overflow are settled as discarded, not counted as completed handlers.
- `waitForIdle` includes queued and active work. It succeeds only when no event is queued, no handler is active, no dispatch is in progress, and the subscription has remained in that state for `idleMs`. New activity restarts the quiet interval. For MQ-backed subscriptions, READY/delayed queue work is included where exposed by the MQ count API.
- Waits are scheduler-cooperative; they do not block an OS thread or poll with `task.sleep()`.
- A handler cannot wait on its own subscription with any `waitFor*` call; such calls are rejected to avoid self-dependency or deadlock.
- All waits require the resource-kind literal `'task.sub'` to make the handle type explicit.

## Runtime design

- Add monotone per-subscription accepted, started, and completed counters.
- Assign each accepted event a monotonically increasing sequence. Maintain a settled-through prefix by checking queued delivery nodes and retained handler-task records, so parallel completion order cannot make `waitForAll` return early.
- Store wait state on the waiting task record; wake waiters on publication, handler start, handler terminal cleanup, cancellation/close, and monotonic timeout expiry.
- Use the existing scheduler timer machinery for quiet-period and maximum-timeout deadlines.

## Test plan

Add focused `task_ude` cases for:

1. started count waits for scheduler execution, including a queued handler;
2. completed count waits for terminal cleanup, not just task creation;
3. `waitForAll` snapshots a watermark and ignores later publications;
4. parallel handlers completing out of order do not release `waitForAll` early;
5. idle waits include queued work and active handlers and restart after new activity;
6. timeout returns false without cancelling the subscription or handlers;
7. invalid handle/type/count/timeout and self-wait rejection;
8. serial and parallel dispatch modes.

Run only the focused `task_ude` cases and directly related build targets; do not run the full suite by default.

## Implementation status (stage795)

Implemented the four public calls, scheduler-owned per-subscription counters and delivery sequences, waiter state on task records, timer-backed quiet windows, timeout results, and focused `task_ude` coverage. The focused cases cover serial start/completion, timeout without cancellation, parallel out-of-order completion, watermark exclusion of later publications, and idle-window restart when later queued work arrives.
