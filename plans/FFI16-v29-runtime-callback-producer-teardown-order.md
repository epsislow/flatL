# FFI16-v29 — Runtime callback-producer teardown ordering

## Problem

`flat_ffi_runtime_destroy()` destroyed callback closures before destroying the
call manager. A native worker could still be executing a C function that holds
and later invokes a callback code pointer. Waiting only for callback dispatches
already inside the trampoline is insufficient: the worker may enter the
trampoline after callback destruction has completed.

## Change

- Destroy the call manager first. Its teardown waits for every accepted native
  worker to finish and joins those workers.
- Destroy callback closures only after all native producers have quiesced.
- Keep the library manager alive until after call-manager teardown, because
  calls may still hold symbol/library pins.
- Continue destroying signatures and libraries after calls and callbacks.

The required order is: call manager/workers, callback closures, signatures,
then library manager.

## Regression test

`make ffi=1 test-ffi-runtime-destroy-callbacks` builds a repository-owned native
fixture that delays before invoking a callback pointer. The test starts the
native call and immediately destroys the FFI runtime. It verifies teardown
waits for the worker and the callback executes before its closure is freed.

## Scope

No callback dispatch semantics, ABI, public FlatL API, or shutdown lease
semantics change. The existing external contract still requires the embedding
to prevent new FFI API entry while runtime destruction is in progress.
