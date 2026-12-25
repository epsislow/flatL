# FFI16-v21 — Runtime-owned FFI call activity leases

## Goal

Connect asynchronous FFI calls to the existing FlatRuntime activity mechanism.
Do not add an FFI scheduler, callback pump, or parallel lifecycle.

## Implementation

- `FlatVmOptions.runtime_context` carries a non-owning owner pointer into VMs
  created by `flat_runtime_run()` and the runtime task factory.
- `VmState` retains that pointer and passes it through `FlatNativeCtx`.
- Standalone VMs keep the pointer NULL and preserve the existing standalone FFI
  behavior without runtime activity tracking.
- `FlatFfiRuntime` initializes its call manager with optional activity hooks.
- Each `ffi.start()` call acquires one `flat_runtime_activity_acquire()` lease
  before starting its native worker.
- The worker releases that exact lease only after `ffi_call()` returns, which
  guarantees that the C function can no longer issue callbacks for that call.
- Completion is signalled to waiters after releasing the lease, and release
  wakes the runtime's existing ready queue through the generic runtime API.
- If shutdown has closed admission, acquire fails and `ffi.start()` fails
  without launching a worker.
- Worker cleanup releases the lease even if the caller never invokes `ffi.wait()`;
  manager destruction still joins workers before freeing call state.

## Shutdown semantics in this increment

- DRAIN: new FFI calls are rejected by activity acquisition; already-started
  native calls run to completion and release their leases.
- CANCEL: the runtime remains non-destroyable while native calls still hold
  leases. This increment does not pretend arbitrary C code can be interrupted.
  A future FFI coordinator participant may request cancellation only for APIs
  that provide a real cancellation mechanism, then poll until worker quiescence.
- No lease is forcibly released while native code may still be executing.

## Optional build requirement

All runtime-owner plumbing uses opaque pointers in generic VM/native interfaces.
The core scheduler and coordinator do not include FFI headers or link libffi.
`ffi=0` must compile and run the same runtime tests. The call-manager hook code
is compiled only as part of the optional FFI sources under `ffi=1`.

## Tests

- Extend `test-ffi-call` to verify one activity acquire per call and exactly one
  release after the native function returns, before waiters observe completion.
- Verify activity acquisition rejection prevents worker creation.
- Run `make ffi=0 flvm -B -j2` and the existing schedule/task/sync/flvm suites.
- Run `make ffi=1 test-ffi-call` and `make ffi=1 test-ffi-vm` where libffi is
  available.
- Verify the runtime task factory and root `flat_runtime_run()` both pass the
  owner pointer; standalone `flat_vm_run_opts()` remains ownerless.

## Non-goals

- No per-VM FFI manager registration with `FlatShutdownCoordinator`; the
  runtime-owned generic activity participant covers the lifetime obligation.
- No forced interruption of arbitrary native functions.
- No callbackWithTask queue or `ffi.setReturn()` VM dispatch yet.
- No changes to FLEditor/WASM FFI availability; FFI remains optional/native.
