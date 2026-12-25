# FFI16 — VM continuation integration design

## Purpose

This plan records the source-level integration contract discovered after validating the standalone callback bridge and its split-phase request API. It is the implementation plan for connecting `FlatFfiCallbackBridge::take()/complete()` to the FlatL VM. It does not claim that synchronous callbacks are available to FlatL programs yet.

## Existing VM mechanisms confirmed in source

- `FlatTaskNativeBridge` is declared in `include/flat_task_native.h` and is copied into VM state.
- `CallFrame` in `src/common/vm.c` already stores `return_ip`, `continuation_kind`, and `continuation_token`.
- The VM currently recognizes `FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE` and completes it at both normal block fall-through and `OP_RETURN`.
- `OP_NATIVE` and `OP_ASSIGN` consume `call_block_requested`, resolve `call_block_id` to a bytecode IP, and push a continuation frame.
- `sync.ocRun()` in `src/lib/mod_sync.c` is the current producer of this request, using `sync_oc_enter` and `sync_oc_complete` hooks installed by `src/common/flat_runtime.c`.

These are useful primitives, but the current continuation contract is specific to `sync.once`; it does not carry callback arguments, callback result type/storage, or failure state.

## Decisions

1. Do not overload `SYNC_ONCE` to represent FFI callbacks. Add a distinct continuation kind and completion contract.
2. A callback request must be associated with the owning VM/task and one stable callback registration. A request token identifies one invocation, not the callback registration itself.
3. VM-side `take()` transfers request ownership to the VM continuation. The VM copies or converts the request payload into VM-owned values before yielding; it must not retain pointers into the request payload after completion.
4. The continuation frame retains only stable identifiers and VM-owned state. It must not store a raw `FlatFfiCallbackRequest *` if the VM may be snapshotted, moved, or torn down independently of the bridge.
5. Completion must be exactly once on every terminal path: normal return, explicit failure, panic, cancellation, and task teardown. A failed handler must wake the native waiter with a deterministic callback failure; it must never leave the C worker blocked forever.
6. Result marshalling is signature-driven. The handler result is converted to the exact callback ABI result type before completing the native request. `void` callbacks have no result buffer. A conversion failure becomes callback failure, not an arbitrary zero-success result.
7. Callback code runs only on the owning VM execution context. The arbitrary native worker only copies ABI bytes, enqueues, and waits.
8. The runtime must not block a scheduler/VM owner on a callback-capable worker without servicing callback requests. `ffi.wait()` and any equivalent join/wait path must either pump the owning VM's callback queue safely or reject the operation with a deterministic error until pumping is available.
9. Recursive callbacks are rejected initially unless the VM's reentrancy rules explicitly prove the nested continuation safe.
10. Keep the async `ffi.callbackWithTask()` design separate. It enqueues copied payloads and publishes task events; it does not use a synchronous result continuation.

## Required implementation sequence

### A. Generalize VM native continuations

- Replace the implicit `SYNC_ONCE`-only completion branch with a small continuation-kind dispatch helper used by both normal block fall-through and `OP_RETURN`.
- Preserve the current `sync.once` behavior byte-for-byte at the API level.
- Add an FFI callback continuation kind with an explicit runtime completion hook and stable request token.
- Define a terminal-failure hook so panic/cancel/teardown cannot strand a native waiter.
- Audit every path that pops or discards `CallFrame`; no continuation may be silently dropped.

### B. Request acquisition and callback dispatch

- Add a runtime bridge hook that takes at most one pending callback request for the current task.
- Resolve the callback registration to its handler block and signature.
- Copy/decode payload into VM-owned FlatValues and arrange handler arguments in a documented order.
- Push a continuation frame and let ordinary VM scheduling execute the handler across any number of quanta.
- Convert the handler result according to the callback signature and complete the native request.

### C. Safe points and wait integration

- Identify VM safe points where a pending callback can be accepted without interrupting an inconsistent native operation.
- Integrate callback service into the worker wait/poll path, not just the normal instruction loop.
- If a wait path cannot safely pump the callback queue, return a deterministic error rather than block indefinitely.
- Ensure cancellation and shutdown reject queued requests and complete claimed requests with failure.

### D. Tests

Use repository-owned C fixtures only.

- callback from a worker while the VM is executing ordinary bytecode;
- handler spans multiple VM quanta;
- callback returns each currently supported scalar ABI type;
- `void` callback;
- callback handler failure/panic wakes the C worker;
- `ffi.wait()` on a callback-producing worker does not deadlock;
- cancellation and VM teardown with queued and claimed requests;
- repeated and recursive callback behavior (recursive initially expected to fail deterministically);
- regression tests for `sync.ocRun()` and existing task continuations.

## Non-goals for this integration

- Struct-by-value arguments or returns.
- Executing FlatL code on a native worker thread.
- A dedicated scheduler thread solely for callbacks.
- Async task callback delivery; that remains governed by `plans/FFI16-async-task-callbacks.md`.

## Current status

- Standalone `FlatFfiCallback` trampoline: implemented and validated by user in Termux.
- Standalone rendezvous bridge: implemented and validated by user in Termux.
- Split-phase `take()/complete()`: implemented and validated by user in Termux.
- VM continuation integration: not implemented.
- `ffi.wait()` callback pumping/deadlock prevention: not implemented.
- FlatL `ffi.callback()` API: not exposed.

## Source locations inspected

- `include/flat_task_native.h`
- `src/common/vm.c`
- `src/lib/mod_sync.c`
- `src/common/flat_runtime.c`
- `include/flat_ffi_callback_bridge.h`
- `src/ffi/flat_ffi_callback_bridge.c`
