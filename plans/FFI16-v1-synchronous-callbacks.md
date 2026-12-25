# FFI16-v1 — Synchronous callbacks

## Goal

Add `ffi.callback(signature, handler)` so a C function invoked through FlatL can call a C-ABI callback trampoline and receive the handler's typed return value synchronously.

This stage starts from the validated `flatL-FFI15-v6.zip` baseline. Existing `ffi.open`, symbol, signature, call, wait, close, and manager teardown behavior must remain compatible.

## Decisions

1. The public FlatL API is `ffi.callback("s32(s32, s32)", #handler)`.
2. A synchronous callback handler sets its pending result with `ffi.setReturn(value)`. This operation does not end the handler; execution continues normally until the block completes. It may be called repeatedly, and the last value wins.
3. If the handler completes without calling `ffi.setReturn()`, the callback returns the zero value for its C return type: integer/boolean `0`, floating-point `0.0`, pointer-like `NULL`; `void` has no return value. `ffi.setReturn()` is invalid outside a synchronous FFI callback handler.
4. The callback's C ABI is described by the existing FFI signature grammar and `libffi`; struct-by-value arguments/returns are out of scope.
5. The callback trampoline never executes FlatL bytecode on an arbitrary native worker thread.
6. A callback made on the VM-owning thread may be dispatched through a VM-controlled callback path. A callback made by an `ffi.start()` worker must rendezvous with the owning VM execution context; the worker waits for the typed result.
7. The existing `FlatTaskNativeBridge.call_block_requested` mechanism is a useful precedent for VM block continuations, but it is not itself the complete FFI callback protocol: callback arguments, return storage, worker wait/wakeup, cancellation, and errors need explicit ownership.
8. The VM/scheduler must not block waiting for a worker while that worker is waiting for a synchronous callback. Any wait/poll path used with callbacks must pump callback requests, or the API must reject that wait mode until a safe pump exists. No silent deadlock.
9. Callback errors cannot unwind through a C ABI boundary. They are captured as callback failure state, translated to a deterministic FFI error at the FlatL boundary, and the C trampoline returns a safe zero-initialized result.
10. Callback and library/symbol lifetimes are independent public handles with internal pins. Closing a public handle must not free a trampoline still active in C.
11. Recursive callbacks must be explicitly supported only where VM reentrancy is safe; otherwise detect and fail deterministically. No unbounded recursive VM entry.
12. Tests use repository-owned C fixture libraries and standalone C harnesses. Do not make SQLite, LMDB, curl, or other optional libraries test dependencies.

## Architecture

- **Callback core:** owns `ffi_cif`, `ffi_closure`, executable trampoline address, signature copy/reference, dispatcher and opaque context. It converts no FlatValue itself.
- **VM bridge:** receives raw ABI arguments, copies/converts them into VM-owned values, schedules the handler on the VM thread, and supplies a typed result to the waiting trampoline.
- **Wait/rendezvous:** request object owns copied arguments, result storage, completion/error state, mutex/condition, and callback lifetime pin. Native worker waits without holding global FFI/VM locks.
- **Scheduler integration:** VM execution services pending synchronous callback requests at safe points. Worker completion waits must service these requests rather than sleeping blindly.
- **Errors:** callback panic/fail is recorded; no C++-style unwinding or longjmp across libffi/C frames.

## Sub-stages

### v1 — ABI trampoline foundation and VM bridge
- Add an independently testable `libffi` closure core.
- Add a C fixture that invokes callbacks and validates integer, floating-point, pointer, and void signatures supported by the current type grammar.
- Add the FlatL `ffi.callback()` handle and handler binding.
- Add VM-thread dispatch and worker-to-VM rendezvous with safe pumping.
- Add lifecycle, recursive invocation, callback error, and close-while-active tests.

### v2 — task callbacks
- Add `ffi.callbackWithTask(topic, "task.topic", event, signature)`.
- Copy callback payloads before returning to C; never publish transient C pointers.
- Use existing task event/subscriber machinery; subscriber extra arguments remain owned by `task.spawnFor()`.

### v3+ — worker/concurrency hardening
- Native worker-thread stress, queue bounds/backpressure, cancellation, manager teardown, and cross-platform coverage.

## Progress

- **Foundation implemented:** `FlatFfiCallback` owns a `libffi` closure, C-ABI code pointer, argument type array, dispatcher, and opaque dispatcher context.
- **Fixture implemented:** repository-owned C functions invoke integer, floating-point, and void callbacks.
- **Standalone regression added:** `make test-ffi-callback-trampoline` / `test/ffi/run_callback_trampoline.sh`.
- **Not yet implemented:** FlatL `ffi.callback()` handle, VM handler invocation, worker rendezvous/pumping, callback error propagation into FlatL, and active-invocation-safe close. The current destroy function requires the owner to ensure no invocation is active; lifecycle pinning is a required follow-up, not a completed guarantee.
- **Validation limitation in this build environment:** the host container does not have libffi headers or `pkg-config` metadata, so the standalone test could not be compiled here. Run it in the user's Termux environment with `make ffi=1 test-ffi-callback-trampoline`.

## Initial implementation boundary

The first code increment isolates and tests the libffi closure/trampoline core and a repository-owned C callback fixture. It deliberately does not yet expose a FlatL callback handle or claim VM-thread rendezvous is complete. This keeps the ABI layer testable while the VM continuation protocol is implemented separately.

## Acceptance criteria

- Existing FFI15-v6 tests remain unchanged and passing.
- Standalone callback-core tests validate trampoline ABI and return-value marshalling.
- VM callbacks run only on a VM-owned execution context.
- `ffi.wait()` cannot deadlock when a worker is waiting for a synchronous callback.
- Callback close/destroy waits for active trampoline invocations and releases all resources.
- No optional third-party library is required by tests.

## v1 implementation update — VM rendezvous primitive

- Added `FlatFfiCallbackBridge`, a small synchronous request queue independent of FlatValue/VM internals.
- Native callers copy a payload into a request and block on a per-request condition variable. The VM-owning thread calls `flat_ffi_callback_bridge_pump()`; the handler runs on that pumping thread and writes a bounded result buffer. The waiting caller receives the result only after the handler completes.
- The bridge tracks active invocations. `destroy()` closes admission, fails queued requests, and waits for active invocations to leave before releasing synchronization primitives.
- Added `make test-ffi-callback-bridge`; the standalone worker/VM-thread rendezvous test passes in the build container.

### Important current boundary

This is the concurrency/continuation primitive only. It is not yet wired into `FlatTaskNativeBridge`, the VM instruction loop, `ffi.wait()`, `ffi.callback()` or `FlatValue` conversion. The VM must pump requests at safe points, and any wait path that could wait on a worker must pump as well. Until that integration exists, do not expose synchronous callbacks to FlatL programs or claim the deadlock case is solved. The bridge destroy contract assumes the VM owner is no longer concurrently calling `pump()` while destruction begins; the caller must stop the pump loop before destroying the bridge.

## Increment FFI16-v2 — bridge pump/destroy lifecycle hardening

### Decisions
- A bridge pump handler is an active bridge operation even while it executes outside the bridge mutex.
- `flat_ffi_callback_bridge_destroy()` closes admission, rejects queued requests, and waits for both waiting invocations and pump handlers already in progress.
- The bridge must not be destroyed from inside its own pump handler; that would wait for the current handler and deadlock.
- A bridge has one VM-side pump owner at a time. Concurrent pumping is not a supported way to execute FlatL handlers in parallel.

### Implementation
- Added `pump_active` accounting around the unlocked handler invocation.
- Destruction now waits until both `active` and `pump_active` reach zero.
- Added `test-ffi-callback-bridge-destroy`, which holds a handler open while another thread destroys the bridge and verifies destruction completes only after the handler is released.

### Validation
- `make test-ffi-callback-bridge` — PASS.
- `make test-ffi-callback-bridge-destroy` — PASS.
- The `ffi=1` Makefile path could not be exercised in this build environment because libffi development files are unavailable. This increment changes only the standalone bridge and its tests; the user previously validated the trampoline ABI in Termux.

### Remaining work
- Integrate callback requests with the VM execution/continuation mechanism.
- Ensure `ffi.wait()` and other blocking points can service synchronous callback requests without deadlock.
- Define callback result/error transfer through a VM call frame before exposing `ffi.callback()` to FlatL.

## Follow-up validation update — bridge lifecycle

- The VM rendezvous bridge now tracks both waiting invocations and handlers currently executing in `pump()`.
- `destroy()` closes admission, fails queued requests, and waits for active invocations and active pump handlers before releasing bridge synchronization state.
- The bridge destroy/pump race is covered by `make test-ffi-callback-bridge-destroy`.
- User validation in Termux: `test-ffi-callback-trampoline`, `test-ffi-callback-bridge`, and `test-ffi-callback-bridge-destroy` all passed.
- This validates the standalone primitives only. It does **not** mean the bridge is connected to the VM instruction loop, worker wait path, or FlatL `ffi.callback()` API.

## Remaining integration questions before exposing the synchronous API

- Identify the correct VM-owned safe points for draining callback requests without running a handler while VM state is inconsistent.
- Ensure worker wait paths can pump callback requests or reject callback-capable waits deterministically; a blind blocking wait is not acceptable.
- Define how a callback request is associated with its owning VM/task and how it is cancelled when that VM/task terminates.
- Convert callback arguments to owned FlatValues and marshal the handler's FlatValue result back to the exact C ABI result type.
- Detect or explicitly constrain recursive callback entry until VM reentrancy guarantees are established.

## Increment FFI16-v4 — split-phase callback request API

### Motivation

A FlatL handler may span multiple VM scheduling quanta. The original `pump(handler)` API executes the complete handler inside one C call and therefore cannot directly represent a VM continuation that is suspended and resumed later.

### Decisions

- Keep `invoke()` as the blocking native-side operation.
- Add `take()` so the VM owner can dequeue a request and retain it while a VM continuation runs.
- Add read-only payload/result-size accessors; the request's payload remains valid until completion.
- Add `complete()` so the VM continuation can publish a status and result after any number of scheduler quanta.
- A taken request pins the bridge (`pump_active`) until exactly one successful `complete()` call. `destroy()` waits for outstanding taken requests as well as native invocations.
- Keep `pump(handler)` as a compatibility convenience implemented on top of `take()`/`complete()`.
- The VM continuation must copy/marshal request bytes into VM-owned values before yielding; it must not retain raw request pointers after `complete()`.

### Implementation and validation

- Added `FlatFfiCallbackRequest` and split-phase `take()` / `complete()` API.
- Added `test-ffi-callback-bridge-split`, which models a handler progressing through multiple scheduler phases before completing the native request.
- Existing pump and destroy behavior remains covered by the original bridge tests.
- Validation in build container: `test-ffi-callback-bridge`, `test-ffi-callback-bridge-split`, and `test-ffi-callback-bridge-destroy` all PASS.

### Boundary

This is the VM-continuation-compatible bridge API, not yet the VM integration itself. It is not connected to `FlatTaskNativeBridge`, VM call frames, `ffi.wait()`, or the FlatL `ffi.callback()` API. Do not claim callback support is exposed until those integrations and deadlock tests pass.

## VM integration source audit (after FFI16-v4)

A source audit confirmed that FlatL already has a native-requested bytecode-block continuation path, currently used specifically by `sync.ocRun()`:

- `FlatTaskNativeBridge` carries `call_block_requested`, `call_block_id`, and `call_block_token`.
- `CallFrame` carries a continuation kind and opaque token.
- `OP_NATIVE` and `OP_ASSIGN` push the requested block as a VM call frame.
- Normal block fall-through and `OP_RETURN` currently complete only `FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE` through `sync_oc_complete`.

This path cannot be reused unchanged for FFI. It has no callback payload ownership, typed callback result, failure completion, or callback-aware worker wait behavior. The detailed integration contract and implementation sequence are in `plans/FFI16-vm-continuation-integration.md`.

The v7 increment added a distinct `FLAT_TASK_NATIVE_CONTINUATION_FFI_CALLBACK` kind plus VM completion/failure hooks. In the current repository snapshot these hooks are not assigned by `FlatRuntime`, no native operation requests a callback block, and `ffi.wait()` does not pump callback requests. The continuation kind is therefore dormant scaffolding, not a working callback path. The source-audited contract and next implementation sequence are documented in `plans/FFI16-v8-vm-callback-integration-contract.md`. Until end-to-end callback and deadlock tests pass, `ffi.callback()` remains unavailable to FlatL programs.
