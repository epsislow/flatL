# FFI16-v25 — Call-manager teardown drains active waiters

## Problem

`flat_ffi_call_manager_destroy()` detached all public call entries and waited
for native workers, but it did not wait for public operations that had already
looked up a call and incremented that call's `references` count. Such an
operation could still be copying a result or releasing its reference while
manager teardown freed the call record and destroyed the manager mutex.

## Implementation

- Manager destruction detaches the public entry list while holding the manager
  mutex, preventing later lookups from finding those handles.
- It waits on the manager condition variable until every detached call has zero
  active public-operation references.
- Only then does it wait for worker completion, join workers, and free call
  records and manager synchronization primitives.
- The public contract explicitly requires the embedding to prevent new API
  entry and concurrent start/close during manager destruction. Already-entered
  wait/result operations are drained by the manager itself.
- Added `test-ffi-call-manager-destroy`, using a repository-owned delayed C
  fixture and a concurrent waiter. The test repeats the teardown race 32 times
  and verifies the waiter receives the native result before teardown returns.

## Scope

- No change to activity lease semantics, callback lifetime, or runtime
  coordinator behavior.
- No FFI dependency added to generic runtime code.
- No arbitrary interruption of native C functions.

## Validation

Run `make ffi=1 test-ffi-call-manager-destroy`, then the existing FFI call,
runtime, and VM suites. Run the normal `ffi=0` runtime smoke tests as well.
