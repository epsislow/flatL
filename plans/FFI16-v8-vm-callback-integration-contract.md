# FFI16-v8 — VM callback integration contract

## Scope

This increment records the source-audited integration boundary for synchronous FFI callbacks. It deliberately does not expose a partially working `ffi.callback()` API. The next code increment must connect the existing libffi closure and split-phase rendezvous bridge to a real VM-owned continuation and prove that `ffi.wait()` cannot deadlock.

## Baseline audited

The supplied repository snapshot contains:

- `FlatFfiCallback` in `src/ffi/flat_ffi_callback.c`, which creates a libffi closure and delegates to an opaque dispatcher.
- `FlatFfiCallbackBridge` in `src/ffi/flat_ffi_callback_bridge.c`, which copies a byte payload, blocks the native caller, and supports split-phase `take()` / `complete()`.
- `FlatFfiRuntime` currently owns library, call, and signature managers only. It has no callback registry or callback bridge ownership.
- `src/lib/mod_ffi.c` exposes open/symbol/signature/start/wait/close and export-inspection functions. It does not expose `ffi.callback()` or `ffi.setReturn()`.
- `FlatTaskNativeBridge` has the v7 `ffi_callback_complete` / `ffi_callback_fail` terminal hooks, and `CallFrame` has the `FLAT_TASK_NATIVE_CONTINUATION_FFI_CALLBACK` kind.
- The VM's native-block continuation dispatch recognizes the FFI callback continuation kind, but the runtime does not assign the two hooks and no native operation requests an FFI callback block. The kind is therefore dormant scaffolding, not an active callback path.
- `ffi.wait()` currently waits through the call manager. There is no callback-request pump in that wait path.

## Required ownership model

1. `FlatFfiRuntime` owns callback handles and pins their signature and any required library/symbol generation for the entire callback lifetime.
2. Each callback handle owns its libffi closure and a dispatcher context. Public close retires the handle; closure memory is freed only after active trampoline invocations have left.
3. A callback invocation creates a bridge request with a unique request token, owned argument bytes, expected result size/type, and terminal status. The native worker may block on this request, but must hold no VM, scheduler, FFI registry, or library-manager lock while waiting.
4. The VM continuation owns the taken request until normal completion, panic/fail, cancellation, or teardown. Exactly one terminal path calls `complete()` or failure completion.
5. The VM must copy and convert all callback arguments into VM-owned `FlatValue`s before yielding or retaining a continuation. Raw `libffi` argument pointers and bridge payload pointers must not outlive the request's active interval.
6. The callback result is converted back to the exact declared C ABI type before waking the native worker. Conversion errors are callback failures; they must not be silently converted into a successful zero result. The C trampoline still returns its pre-zeroed result as the safe ABI fallback.

## VM continuation contract

The v7 `CallFrame` continuation token is not sufficient by itself unless it resolves to an owned callback request in the same VM/task. The implementation must:

- add an explicit request-acquisition path to the task bridge, returning a callback request token and handler block id;
- attach callback arguments and result-type metadata to VM-owned continuation state (not global mutable scratch);
- enter the handler block with a dedicated callback frame;
- make `ffi.setReturn(value)` legal only while that callback frame is current, retaining the last successfully converted pending result;
- use the declared zero default if the handler returns normally without `ffi.setReturn()`;
- call completion only on normal handler completion; route panic, conversion error, task cancellation, and VM teardown through exactly one failure completion;
- preserve the existing `sync.ocRun()` continuation behavior unchanged.

A callback continuation may span multiple VM scheduling quanta. It must not depend on `flat_ffi_callback_bridge_pump()` executing an entire handler synchronously.

## Deadlock-free worker wait

The most important integration constraint is the worker cycle:

`VM task -> ffi.wait(call) -> native worker -> C function -> callback trampoline -> waits for VM handler`.

A blind blocking `ffi.wait()` deadlocks this cycle. Before callbacks are exposed, implement one of these explicit policies:

- preferred: `ffi.wait()` waits in scheduler-sized intervals, services pending callback requests on the VM thread, and resumes waiting; or
- interim safe restriction: detect that the awaited call can invoke a callback and fail with a deterministic `ffi.wait.callback-pump-unavailable` error until a pump-capable wait is implemented.

Do not use arbitrary polling sleeps, execute FlatL bytecode on the native worker, or hold scheduler/FFI locks while entering a callback handler.

## Recursion and concurrency

- One VM owns callback-handler execution. Multiple native workers may enqueue requests, but handlers for one VM are serialized unless the VM is explicitly made reentrant in a separate design.
- Recursive callback entry while a callback handler is active must be detected and either queued safely or rejected deterministically. It must not re-enter mutable VM state.
- Queue capacity and overload behavior must be explicit and bounded. A full queue returns a callback failure to C; it must not block while holding a global lock.
- Cancellation and VM teardown must wake all native workers waiting on requests before callback bridge destruction.

## Implementation sequence

### v8 — runtime and VM ownership plumbing

- Add a callback registry to `FlatFfiRuntime`, including active-invocation pinning and safe retirement.
- Define the task-bridge request-acquisition interface and its runtime implementation.
- Extend VM continuation state to carry callback request identity, copied arguments, expected result type, and pending result.
- Add VM-only tests for callback frame entry, `ffi.setReturn()` scope/last-value behavior, default-zero completion, panic failure, and teardown failure.
- Keep the public API unavailable until the bridge and wait path are connected end to end.

### v9 — callback-aware `ffi.wait()` and end-to-end fixture

- Add callback-aware wait/pump behavior with no lock held across VM handler execution.
- Expose `ffi.callback()` and `ffi.setReturn()` only after the end-to-end path is functional.
- Use repository-owned C fixtures that call the callback from the `ffi.start()` worker and return its value to the native caller.
- Test integer and floating-point returns, zero default, repeated `setReturn`, panic, close while active, cancellation, multiple workers, recursion policy, and bounded-queue overload.

### v10 — hardening and portability

- Stress races among callback close, library close, call close, task cancellation, and manager teardown.
- Validate supported platforms/ABIs individually; do not infer PE or Mach-O support from ELF tests.

## Acceptance criteria

- Existing `sync` tests and FFI call/lifecycle tests remain green.
- A C fixture invoked through `ffi.start()` can call a FlatL callback and receive the correct typed result.
- The callback handler always executes on the VM-owning thread.
- `ffi.wait()` does not deadlock when the native worker is waiting for a callback.
- Callback panic/cancel/teardown wakes the native worker and produces deterministic failure.
- Callback/library/symbol handles remain alive until every active invocation releases its pin.
- No optional third-party library beyond the existing libffi dependency is added to tests.

## Validation status for this planning increment

No runtime behavior is changed by this plan. The user's preceding validation of FFI16-v7 established that the VM builds, the 36 `sync` tests pass, and the 12 FFI VM tests pass. Those results do not validate callback dispatch because no FlatL callback is currently registered or invoked.
