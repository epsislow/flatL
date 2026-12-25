# FFI16-v31 — Callback lifetime and concurrent close safety

## Goal

Harden callback shutdown when a native producer can still invoke a callback
pointer concurrently with callback retirement. Keep the existing libffi
trampoline, Runtime Event Broker, and `task.spawnFor()` path. Do not introduce a
new callback queue, scheduler, or broker.

## Lifecycle API

- Registering a callback against an owner `FlatRuntime` acquires an external
  activity lease that remains held independently of `ffi.start()` worker leases.
  This covers callbacks retained by C and invoked after the original worker has
  returned.
- `ffi.retireCallback(callback)` closes callback admission and waits for every
  dispatch already admitted to finish, then releases the callback activity lease.
- Retirement cancels the callback's matching `ffi` event subscriptions.
- The executable libffi closure remains allocated after retirement. Calls made
  through its pointer become no-ops (zero result for non-void generic callbacks;
  task callbacks are already `void`).
- `ffi.callbackCode(callback)` continues returning the pointer while retired,
  allowing the embedding to unregister it from the native producer.
- The owner then unregisters/stops/joins every native producer and calls
  `ffi.closeCallback(callback)` to reclaim the closure and callback context.
- Direct `ffi.closeCallback()` remains compatible for callers that have
  already stopped and joined all producers. Final close is not safe while a
  producer may still enter the pointer.

This two-phase contract separates admission shutdown from executable-memory
reclamation. It closes the race where a thread has entered the libffi closure
but has not yet acquired the callback lifecycle mutex: after retirement, the
closure and callback state remain alive, so late entries can safely observe the
closed gate and return. Reclamation happens only after the external producer is
quiescent.

## Implementation

- Add `flat_ffi_callback_retire()` to set the closing gate and drain active
  dispatches without freeing the closure.
- Add a callback-owned activity lease at registration and release it exactly
  once when the callback is retired.
- Add `flat_ffi_runtime_callback_retire()` and expose it as
  `ffi.retireCallback(callback)`.
- Make callback destruction reuse retirement before freeing the closure.
- Keep runtime callback entries and task callback contexts alive between retire
  and close.
- Keep `ffi.closeCallback()` as the final reclamation operation; existing v30
  callers that already wait for their native call remain valid.

## Regression coverage

- Extend the FFI runtime lifecycle test with a producer thread that repeatedly
  calls the callback pointer.
- Retire while that producer is still running; verify retirement drains an
  already-entered dispatch, subsequent invocations remain safe no-ops, the
  callback pointer remains available, and the dispatch count no longer changes.
- Stop and join the producer, then close the callback and verify its handle is
  no longer available.
- Update the VM async task callback case to exercise `ffi.retireCallback()`.
- Extend the DRAIN/CANCEL activity integration test to prove a callback lease
  remains after the `ffi.start()` worker has completed and is released only by
  retirement.

## Validation

Run `make ffi=1 test-ffi-runtime`, `make ffi=1 test-ffi-task-callback`,
`bin/run_tests mod_ffi -v`, and the existing FFI lifecycle/call regression
suite. The v30 baseline remains the starting point; v31 is not validated until
these tests pass on the user's Termux environment.
