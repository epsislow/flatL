# FFI16-v9 — Runtime-owned synchronous callback handles

## Scope

This increment adds callback-handle ownership to `FlatFfiRuntime`. A callback is
created from an existing signature handle, receives a distinct runtime handle,
and exposes its libffi executable code pointer while the handle remains open.
Closing the callback removes the handle and destroys its libffi closure. Runtime
teardown destroys any callbacks still registered before tearing down the other
FFI managers.

## API

- `flat_ffi_runtime_callback_add(runtime, signature_id, dispatch, user, out_id, error, capacity)`
- `flat_ffi_runtime_callback_code(runtime, callback_id)`
- `flat_ffi_runtime_callback_close(runtime, callback_id)`

Callback handles use their own monotonically increasing ID sequence and the
same exact-integer ceiling used by signature handles. Invalid signature IDs,
invalid callback IDs, allocation failures, and handle exhaustion fail without
publishing a partial handle.

## Lifetime contract

The runtime owns each `FlatFfiCallback` closure. The caller must guarantee that
native code can no longer enter a callback's code pointer before closing that
callback handle or destroying the runtime. The current API does not provide
cross-thread admission fencing or wait-for-active-entry semantics; those belong
to the subsequent VM callback continuation integration and must not be inferred
from this registry.

A callback copies the parsed ABI description during `flat_ffi_callback_create`,
so its source signature handle may be closed independently after callback
creation. Closing a callback invalidates only that callback ID.

## Validation

`test/ffi/runtime.c` now checks callback creation from a signature, executable
code lookup and invocation, signature-close independence, callback close, and
stale-handle rejection. Run with:

```sh
make ffi=1 test-ffi-runtime
```

This increment does not yet execute FlatL callback blocks, enqueue VM
continuations, implement `ffi.setReturn`, or solve callback/`ffi.wait()`
re-entrancy. Those remain later integration work.
