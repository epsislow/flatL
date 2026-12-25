# FFI16-v19 — Shutdown participant failure safety

## Scope

Harden the shared `FlatShutdownCoordinator` before attaching FFI managers.
A participant error must never be interpreted as successful shutdown.

## Contract

- `request_drain`, `request_cancel`, legacy `request_stop`, and `poll` may fail.
- A failed participant enters a terminal FAILED state for this coordinator.
- `flat_shutdown_coordinator_poll()` returns `-1` while any participant has
  failed; it continues polling other participants so their cleanup can progress.
- `flat_shutdown_coordinator_complete()` returns true only when every
  participant is COMPLETE. FAILED is not COMPLETE.
- Runtime lifecycle therefore remains DRAINING/CANCELLING and destruction is
  blocked if any participant cannot confirm quiescence.
- Recovery/retry of a failed participant is deliberately not implicit. A
  future explicit recovery API would need participant-specific guarantees.

## FFI boundary and optional build

`FlatFfiRuntime` is owned by each `VmState`; `FlatShutdownCoordinator` is owned
by `FlatRuntime`. A single raw pointer registration would be incorrect when a
runtime has multiple task VMs. The future FFI integration must enumerate or
otherwise safely retain all VM-owned FFI runtimes, and unregister them before
VM teardown. It must remain behind `ffi=1`; `ffi=0` must not include FFI headers,
objects, symbols, or dependencies in the core coordinator/runtime.

## Validation

- `test/core/shutdown_coordinator_smoke.sh`
- `make ffi=0 flvm -B -j2`
- `make ffi=1 flvm -B -j2`
- `bin/run_tests 'schedule[39,40]' -v -o`
- `bin/run_tests schedule -v -o`
- `bin/run_tests task -v -o`
- `bin/run_tests sync -v -o`
- WASM FLEditor graceful and forced shutdown paths.

This increment changes only shared coordinator failure semantics and its smoke
test. It does not claim FFI manager registration is complete.

> FFI16-v20 note: FAILED participants remain registered and block completion. The new unregister API cannot erase a failed shutdown obligation.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
