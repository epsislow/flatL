# FFI16-v13 — Simplify synchronous callback scope

## Decision

The initial synchronous callback implementation will use direct same-thread execution only, and only after the native invocation boundary is proven safe for VM re-entry.

A synchronous `ffi.call()` entry point is a prerequisite. `ffi.start()` remains worker-thread execution; callback attempts from that path are rejected deterministically.

## Excluded

No FFI callback request registry, request tokens, scheduler wakeups, callback-specific VM continuations, condition-variable rendezvous, or pump loop in the initial synchronous path. Recursive callback entry is rejected initially. `callbackWithTask()` remains a separate future feature.

## Return semantics

`ffi.setReturn(value)` sets/replaces the pending typed result without ending the handler. The last value wins. Natural handler completion without a setReturn returns the C type's zero value: integer/boolean 0, float 0.0, pointer NULL, and no value for void.

## Implementation status

This was a scope and cleanup decision, not a public callback implementation. The next step is a source audit of the native call boundary and VM re-entry safety. Do not expose `ffi.callback()` until that audit supports a safe implementation.


## Status

Superseded by `FFI16-v15-cooperative-task-callbacks.md`. The active design allows callback-capable calls from the managed root task or child tasks, with cooperative waiting and scheduler-dispatched callback handlers.


## Supersession

This historical same-thread direction was superseded by FFI16-v15 cooperative Task callbacks and FFI16-v16/v17 runtime external-activity leases and shutdown lifecycle alignment. Do not use direct same-thread VM re-entry for callback delivery. Callback workers must be owned by the FFI manager and participate in the existing FlatRuntime graceful/forced shutdown contract.


## Current lifecycle direction

The old same-thread callback scope remains superseded. The active design uses
Task-dispatched callbacks and the existing FlatRuntime coordinator. DRAIN and
CANCEL are distinct participant modes; see
`plans/FFI16-v18-shutdown-coordinator-modes.md`.

## Shutdown coordinator ownership note

`FlatShutdownCoordinator` is owned by `FlatRuntime`, while `FlatFfiRuntime`
is owned per `VmState`. Future FFI participation must account for every VM
owned by a runtime and must unregister safely before VM teardown. Do not
register one assumed-global FFI pointer. Core runtime/coordinator builds must
remain independent of libffi (`ffi=0`). A participant request or poll error
is not successful quiescence and must keep runtime destruction blocked.

> FFI16-v20 note: shutdown participant contexts are caller-owned. A VM-owned FFI runtime must not be registered by borrowing its embedded address unless coordinator completion is guaranteed before VM teardown. See `FFI16-v20-shutdown-participant-registration-lifetime.md`.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
