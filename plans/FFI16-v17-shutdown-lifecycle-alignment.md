# FFI16-v17 — Align external activity with runtime shutdown

## Goal

Make generic external-activity leases obey the existing FlatRuntime lifecycle
for both graceful DRAIN and forced CANCEL. Preserve the existing shutdown
coordinator as the only participant orchestration mechanism; do not create an
FFI-specific shutdown loop.

## Implemented

- External activity leases now prevent lifecycle transition to STOPPED in both
  DRAINING and CANCELLING.
- `flat_runtime_destroy()` already rejects outstanding leases; this remains true
  after forced cancellation.
- Added `schedule#040`, which escalates DRAIN to CANCEL while a lease is active,
  verifies BLOCKED/IN_PROGRESS status, verifies destruction is rejected, then
  releases the lease and verifies STOPPED/COMPLETE.
- Clarified the public API contract: CANCEL does not revoke a producer's pointer
  or free its lease. The owner must cancel/quiesce the producer and release only
  after no further runtime entry is possible.
- Updated FFI16-v15/v16 design plans to make shutdown ownership explicit.

## Existing shutdown architecture

`FlatRuntimeShutdownMode` already exposes DRAIN and CANCEL. The runtime owns a
`FlatShutdownCoordinator` with ordered participants (`request_stop()` and
`poll()`). FLEditor WASM forwards its browser Stop mode to the same runtime API;
this is not a FLEditor-only feature.

The current coordinator participants include raw transports and HTTP. Their
force-stop path is invoked for CANCEL. DRAIN must not call the raw transport
force-close participant. The current coordinator interface does not yet model
separate graceful and forced participant hooks, and runtime CANCEL currently
begins/polls it synchronously once. Those limitations must be addressed before
an asynchronous FFI manager is registered.

## Follow-up after FFI16-v18

The coordinator mode split and repeated status polling are implemented in
`FFI16-v18-shutdown-coordinator-modes.md`. Remaining work:

1. Add participant progress notification/wakeup for asynchronous completion
   rather than relying only on host status polling.
2. Register the FFI call/callback manager as a runtime participant.
4. DRAIN: reject new FFI calls/callback registrations, allow accepted native
   calls and callback requests to finish, dispatch their Task handlers, join
   workers, then release leases.
5. CANCEL: reject new work, cancel pending callback requests and wake every C
   thread waiting for a callback result, request native producer stop, join
   workers, and release leases only after callbacks can no longer enter.
6. Keep runtime destruction guarded until participant completion and zero leases.
7. Preserve the cooperative scheduler's external-activity wait and lost-wakeup
   protection for DRAIN. CANCEL must not dispatch new callback handlers after
   cancellation has taken effect.
8. Verify both native builds and FLEditor WASM; WASM must use the same lifecycle
   API but must not assume native FFI worker threads exist.

## Tests

- `schedule#039`: idle scheduler waits on an external activity lease and wakes
  when it is released.
- `schedule#040`: DRAIN and CANCEL both retain runtime ownership until lease
  release; destroy is rejected in both modes.
- Re-run the existing `task`, `channel`, `sync`, `schedule`, and `flvm` suites,
  especially `flvm#041`, `flvm#043`, `flvm#081`, plus FLEditor shutdown smoke
  tests. These suites already cover task cancellation, channel waiters,
  scheduler wakeups, runtime shutdown, and browser Stop forwarding.

## Validation

Not yet validated on Termux. Run the focused schedule tests and broader suites
on the target environment before accepting this increment.

## Shutdown coordinator ownership note

`FlatShutdownCoordinator` is owned by `FlatRuntime`, while `FlatFfiRuntime`
is owned per `VmState`. Future FFI participation must account for every VM
owned by a runtime and must unregister safely before VM teardown. Do not
register one assumed-global FFI pointer. Core runtime/coordinator builds must
remain independent of libffi (`ffi=0`). A participant request or poll error
is not successful quiescence and must keep runtime destruction blocked.

> FFI16-v20 note: participant contexts are caller-owned. Pending or failed participants cannot be unregistered; completed participants can be detached safely.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
