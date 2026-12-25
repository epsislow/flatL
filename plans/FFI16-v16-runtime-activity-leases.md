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

## Shutdown contract clarification (FFI16-v17)

Activity leases are outstanding runtime ownership, not merely a scheduler-idle
hint. They gate `STOPPED` and `flat_runtime_destroy()` in **both** shutdown
modes:

- DRAIN closes admission and lets accepted work/callback delivery finish. The
  scheduler remains alive while a lease exists; shutdown status remains
  BLOCKED once no runnable work remains.
- CANCEL closes admission and asks the activity owner to cancel/quiesce its
  producer. The scheduler may stop dispatching callback work, but the runtime
  must remain CANCELLING and non-destroyable until the owner has made further
  runtime entry impossible and released its lease.

A lease is not forcibly freed by the runtime. Doing so could free runtime state
while a native producer still holds a callback/context pointer. The FFI manager
must become a shutdown participant and own producer cancellation, callback
request completion/cancellation, worker joining, and lease release.

The current coordinator has a force-stop `request_stop()` / `poll()` contract.
Before registering FFI, the coordinator integration must provide a graceful
admission/drain phase distinct from forced cancellation: raw transport close
must not be invoked merely because DRAIN began. The FFI participant must be
polled until quiescent; a single poll during CANCEL request is insufficient
for an asynchronous participant.


## Coordinator mode integration (FFI16-v18)

The coordinator now receives DRAIN and CANCEL separately. DRAIN invokes only
graceful participant callbacks and preserves accepted transport work. CANCEL
escalates still-pending participants to their forced callback. Runtime shutdown
status polls participants repeatedly, and STOPPED remains gated on coordinator
completion as well as zero activity leases. See
`FFI16-v18-shutdown-coordinator-modes.md`.

## Shutdown coordinator ownership note

`FlatShutdownCoordinator` is owned by `FlatRuntime`, while `FlatFfiRuntime`
is owned per `VmState`. Future FFI participation must account for every VM
owned by a runtime and must unregister safely before VM teardown. Do not
register one assumed-global FFI pointer. Core runtime/coordinator builds must
remain independent of libffi (`ffi=0`). A participant request or poll error
is not successful quiescence and must keep runtime destruction blocked.

> FFI16-v20 note: activity leases and shutdown participant registrations have separate ownership. A lease does not authorize freeing a participant context; the coordinator must first observe participant completion.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
