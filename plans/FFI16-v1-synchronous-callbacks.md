# FFI16-v1 — Synchronous callbacks

## Goal

Add `ffi.callback(signature, handler)` and `ffi.setReturn(value)` for C callbacks invoked synchronously by a native function running on the VM-owning thread.

## Agreed initial scope

1. The public registration form is `ffi.callback("s32(s32, s32)", #handler)`.
2. The handler sets its pending result with `ffi.setReturn(value)`. This does not terminate the handler; execution continues normally. Repeated calls replace the pending result; the last value wins.
3. If the handler completes without calling `ffi.setReturn()`, return the zero value for the C return type: integer/boolean `0`, floating-point `0.0`, pointer-like `NULL`; `void` has no result.
4. `ffi.setReturn()` is valid only inside a synchronous FFI callback handler.
5. Struct-by-value arguments and returns remain out of scope.
6. The first public callback path is restricted to a native call executed on the VM-owning thread. It must not dispatch FlatL bytecode on an arbitrary native worker thread.
7. `ffi.start()` executes the native function on a worker thread. Callbacks originating from that worker are rejected deterministically in the initial implementation; they must not block waiting for a VM pump that does not exist.
8. A synchronous `ffi.call(symbol, signature, args)` entry point is a prerequisite for the initial callback API. Its implementation must establish a proven safe boundary for direct VM handler execution before callback registration is exposed.
9. Recursive callback entry is rejected initially unless VM reentrancy is separately proven safe.
10. `ffi.callbackWithTask()` is a separate future feature. It must copy callback payloads before returning to C and dispatch through the existing task event/subscriber machinery.
11. Tests use repository-owned C fixture libraries and standalone C harnesses; no optional database/network libraries are test dependencies.

## Deliberately excluded from the initial synchronous path

- Callback request registries and request tokens.
- Scheduler wakeups, callback-specific `CallFrame` continuations, condition-variable rendezvous, and VM pump loops.
- Callback execution from `ffi.start()` worker threads.
- Struct-by-value ABI support.

The standalone `FlatFfiCallbackBridge` remains an independently testable primitive; it is not part of the initial same-thread callback path.

## Status

This initial same-thread design is superseded by `FFI16-v15-cooperative-task-callbacks.md`. The active direction uses a C-side rendezvous and cooperative Task Scheduler dispatch; do not implement direct same-thread VM re-entry from this historical plan.

## Progress

- The libffi closure/trampoline foundation and repository-owned C callback fixture exist and are independently tested.
- The VM rendezvous bridge and its lifecycle/split-phase tests exist as isolated primitives.
- Runtime-owned callback handle storage and active-dispatch draining exist.
- The first public FlatL callback API and safe direct VM re-entry are not implemented.
- The same-thread callback direction is superseded. Current implementation direction is the cooperative Task rendezvous in `FFI16-v15-cooperative-task-callbacks.md`, supported by the generic scheduler activity leases in `FFI16-v16-runtime-activity-leases.md`.

## Acceptance criteria

- Existing FFI15 behavior remains unchanged.
- Existing `sync.once` continuation behavior remains unchanged.
- No FFI-only VM continuation state or hooks remain until a concrete implementation needs them.
- Worker-thread callback attempts fail deterministically; no deadlocks or VM access from foreign threads.
- Callback return conversion, zero default, repeated `ffi.setReturn()`, callback errors, and lifecycle are covered before the public API is considered complete.
