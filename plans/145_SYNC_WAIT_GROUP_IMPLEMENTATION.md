# Plan 145 — Sync WaitGroup (`wg`) Implementation

Stage 544 implementation checkpoint, delivered in Archive 547.

## Public API

```text
sync.wgCreate() -> waitGroupId
sync.wgAdd(waitGroupId, taskIdsList)
sync.wgClose(waitGroupId)
sync.wgWait(waitGroupId) -> summary
```

The API registers actual task IDs; it does not expose a manual counter or
`wgDone()` operation. `wgAdd` validates the complete non-empty list before
committing registration, rejects unknown IDs and duplicates within or across
Add calls, and records tasks that were already terminal. The initial maximum
batch size is 4096 task IDs. `wgClose` seals the group. `wgWait` requires a
closed group, suspends through the scheduler until all registered tasks are
terminal, and supports multiple concurrent waiters.

## Result contract

The summary contains numeric fields:

- `total`: number of registered task IDs.
- `completed`: successful `FLAT_TASK_COMPLETED` outcomes.
- `failed`: `FLAT_TASK_FAILED` outcomes, including PANIC.
- `cancelled`: `FLAT_TASK_CANCELLED` outcomes.
- `panicked`: PANIC subset of `failed`.

The caller retains task IDs and can use `task.result(taskId)` to inspect each
task's exit code, termination and diagnostic. Concurrent waiters receive the
same summary. The group is reclaimed after the final concurrent waiter
returns; a completed group that is never waited remains until runtime teardown.
It does not own terminal task records.

A task cannot wait on a group containing itself. Wait-graph cycle detection
uses every still-live registered task as an outgoing dependency. Waiting while
holding a Channel transaction is rejected. Cancellation removes a waiter from
the queue and does not cancel other registered tasks. Registered task
cancellation is recorded as a terminal outcome exactly once.

## Implementation

- Added runtime-owned WaitGroup registry and opaque IDs allocated from the
  runtime handle sequence.
- Added atomic task-ID list registration, terminal outcome tracking and
  `wgClose` sealing.
- Added scheduler-aware `wgWait`, multi-task wait dependencies, deadlock checks
  and broadcast wakeup for all concurrent waiters.
- Integrated automatic completion accounting for normal completion, FAIL,
  PANIC and cancellation, including already-terminal tasks at Add time.
- Added distinct `sync.wg.*` PANIC diagnostics.
- Added `sync#004`, source and FLEditor examples, and the dedicated native
  runtime test helper.

## Validation

- `make -j2` — PASS.
- `make docs` — PASS.
- `bin/run_tests 'sync[4]' -v -e` — PASS.
- The focused test covers cooperative and native worker-pool scheduling,
  cancellation, atomic Add rollback, invalid handle/task IDs, duplicate IDs,
  repeated Close, Wait-before-Close, self-wait, Channel-transaction rejection,
  task success/FAIL/PANIC/CANCEL, empty groups, already-terminal tasks,
  multiple waiters, and both examples.
- Full synchronization and FLVM suites are intentionally left to the user.
