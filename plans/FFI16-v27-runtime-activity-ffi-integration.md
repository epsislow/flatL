# FFI16-v27 — FFI/runtime activity lease integration

## Goal

Validate the complete ownership boundary between `FlatFfiRuntime` and its
non-owning `FlatRuntime` owner, rather than testing generic activity leases in
isolation.

## Behavior covered

- An `ffi.start()` worker acquires exactly one owner-runtime activity lease.
- DRAIN closes admission, reports BLOCKED while the native call remains active,
  and rejects a second FFI call.
- CANCEL closes admission, reports IN_PROGRESS while the accepted native call
  remains active, and rejects a second FFI call.
- Runtime destruction is rejected while the native worker still owns a lease.
- Worker completion releases the lease; the accepted call remains readable.
- The FFI runtime must be destroyed before its non-owning owner runtime, because
  its activity hooks retain the owner pointer even after the last lease is gone.
- Once FFI runtime teardown is complete, shutdown can reach COMPLETE and the
  owner runtime can be destroyed.

## Test

`make ffi=1 test-ffi-runtime-activity` executes 16 DRAIN and 16 CANCEL cycles
against a repository-owned C fixture. The test intentionally uses only pointer-
free scalar arguments and does not add a VM callback or scheduler dispatch path.

## Scope

This does not make arbitrary C calls interruptible on CANCEL. CANCEL closes new
admission and waits for accepted native calls to return naturally. It also does
not allow concurrent API entry during manager/runtime destruction; the host
must continue to enforce the documented external lifetime boundary.
