# Stage 157 — Runtime-wide Graceful Task Termination

## Goal

FLEditor Stop must close admission and cooperatively terminate every task in the
active runtime. It must not use DRAIN as its user-facing Stop operation because
DRAIN intentionally preserves unresolved waits and can report BLOCKED.

## Stop protocol

1. Disable new UI/runtime work.
2. Close all UIWeb windows and forward their close events into the runtime.
3. Request `FLAT_RUNTIME_SHUTDOWN_CANCEL`. This is cooperative runtime cancellation,
   not asynchronous thread termination: running tasks observe it at scheduler safe
   points; waiting/created/runnable tasks are claimed by scheduler-owned cleanup.
4. Cancel all event subscriptions and discard queued deliveries for both DRAIN and
   CANCEL. Already-dispatched handlers are allowed to reach their cancellation
   cleanup through the same task lifecycle.
5. Keep scheduling until every accepted task is terminal and task-owned runtime
   resources have been released. Only then show the Shutdown Report.

## DRAIN versus Stop

- DRAIN remains available to hosts that want accepted work to finish naturally.
  Unresolved WAITING tasks can correctly produce BLOCKED.
- FLEditor Stop uses CANCEL because its intent is to stop the entire program,
  including tasks waiting on UIWeb, MQ, task dependencies, synchronization, timers,
  and event subscriptions. Cancellation cleanup remains scheduler-owned.
- This does not introduce language-level `finally`/`defer` execution. Native runtime
  ownership cleanup (transactions, wait registrations, locks/references, MQ
  deliveries, event handler accounting, VM state) must complete before a task is
  published as CANCELLED.
- A running native handler that does not return to a scheduler safe point cannot
  be asynchronously interrupted. Such a handler may delay graceful termination;
  diagnostics must identify it rather than falsely reporting completion.

## Implementation in this checkpoint

- FLEditor Stop now requests runtime-wide CANCEL after closing UIWeb.
- The WASM runtime shutdown bridge now cancels event subscriptions and queued
  deliveries for both DRAIN and CANCEL.
- The modal wording describes runtime-wide cooperative cleanup rather than DRAIN.
- The existing Force Stop action remains an escalation request; hard interruption
  of arbitrary native C code is intentionally not claimed.

## Validation

- `node test/fleditor/shutdown_modal_smoke.mjs`
- `node test/fleditor/shutdown_diagnostics_smoke.mjs`
- Focused FLVM runtime shutdown/cancellation tests.
