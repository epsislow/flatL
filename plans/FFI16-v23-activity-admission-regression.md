# FFI16-v23 — Activity admission and lease accounting regression

## Scope

This increment strengthens the standalone FFI call-manager regression for the
owner-runtime activity hooks introduced in v21. It does not change production
FFI or scheduler behavior.

## Coverage

- A runtime activity-acquire hook may reject a new native call. `ffi.start()`
  must return `ffi.call.runtime-not-accepting-activity`, leave the output handle
  zero, and must not call the release hook.
- After admission is reopened by the test probe, two independent calls each
  acquire a unique lease.
- Each worker releases exactly its own lease once after the native function
  returns. Both releases must occur before `ffi.wait()` observes completion.
- Closing public Symbol and Library handles while both calls are active must not
  invalidate the calls or their lease ownership.
- After both calls complete, no activity lease or native generation pin remains
  after call handles are closed.

## Validation

Run `make ffi=1 test-ffi-call`. Also retain the existing `ffi=0` runtime and
scheduler test matrix, plus `make ffi=1 test-ffi-runtime` and
`make ffi=1 test-ffi-vm`.

## Non-goals

No test-only production hooks are added to force OS thread-creation failure.
No `FlatShutdownCoordinator` FFI participant, callback task queue, or arbitrary
native-call cancellation is introduced.
