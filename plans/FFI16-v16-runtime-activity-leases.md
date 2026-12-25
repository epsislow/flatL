# FFI16-v16 — Runtime external-activity leases

## Goal

Keep the existing cooperative scheduler alive while external work can still
publish scheduler input, without adding an FFI-specific scheduler or blocking
inside `ffi.wait()`.

## Implemented runtime API

- `flat_runtime_activity_acquire(runtime, &id)` creates a unique runtime-owned
  lease while the runtime is RUNNING.
- `flat_runtime_activity_release(runtime, id)` releases that exact lease once;
  unknown IDs and duplicate releases fail.
- `flat_runtime_activity_pending(runtime)` reports the active lease count.
- Runtime destruction is rejected while any lease remains.
- DRAIN treats leases as outstanding work; CANCEL may stop scheduling, but
  owners must release leases before runtime destruction.

## Scheduler behavior

For unbounded `flat_runtime_schedule(..., max_quanta=0, ...)`, an idle
scheduler waits on the existing ready queue while at least one activity lease
exists and lifecycle remains RUNNING. It does not hold `scheduler_mutex` while
waiting. Each loop captures the ready-queue wake epoch before inspecting idle
state; a producer wake between that capture and the wait is observed by
`flat_ready_queue_wait_since()`.

Lease acquire/release wake the existing queue. Event publication continues to
use the same queue wake path. Finite-quantum calls retain bounded behavior and
do not wait for external activity. Worker-pool mode already has an idle wait
using the same queue and continues to use that path.

## FFI relationship

A callback-capable FFI call acquires a lease before its C worker starts. The C
callback trampoline enqueues copied arguments and wakes the scheduler. The
scheduler publishes the configured Task event and executes its handler. When
the native function has completed and cannot issue more callbacks, FFI releases
the lease and publishes external-call completion. The initiating FlatL task
waits cooperatively using existing task wait machinery.

## Tests

- `schedule#039` verifies that the unbounded cooperative scheduler remains
  waiting while a lease exists, wakes on lease release, exits cleanly, and
  rejects duplicate release.
- Re-run existing `schedule#022`, `schedule#037`, `flvm#043`, `flvm#081`, and
  the broader `task`, `channel`, `sync`, `schedule`, and `flvm` suites.

## Scope

This increment adds generic runtime scheduling infrastructure only. It does
not yet add `ffi.callbackWithTask()`, `ffi.setReturn()`, callback request
queues, or FFI worker completion integration. The new lease API is the runtime
liveness primitive for those later increments.

## Validation status

Source changes and focused test are added. Build and runtime tests must be run
on the target Termux environment before marking this increment validated.
