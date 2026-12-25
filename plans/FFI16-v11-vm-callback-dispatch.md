# FFI16-v11 — VM callback dispatch and scheduler rendezvous

## Status

Design/integration increment based on the validated FFI16-v10 baseline. This
increment is intentionally plan-only: it defines the missing runtime/scheduler
contract before changing task scheduling or VM execution. No callback execution
through FlatL bytecode is claimed by this document.

## Current baseline

The v10 baseline provides:

- libffi callback trampolines with signature-based argument/result storage;
- runtime-owned callback handles and copied signature metadata;
- active-dispatch draining during callback close;
- a callback bridge with owned request payloads and split-phase `take()` /
  `complete()` operations;
- VM call-frame continuation kinds for `SYNC_ONCE` and `FFI_CALLBACK`, plus
  terminal completion/failure hooks.

The remaining gap is the operational path from a native callback invocation to
an eligible VM task, execution of the registered FlatL block, and completion
of the waiting native invocation. The VM continuation enum and terminal hooks
alone do not provide request admission, scheduler wakeup, or request-to-frame
ownership.

## Execution model for the first integrated version

The first supported synchronous callback path MUST use a native call running
on an FFI worker/call handle (`ffi.start`). A native worker may enter the
callback trampoline, enqueue a request, and wait for its typed result while
the VM task remains schedulable. The scheduler/VM owner thread claims the
request, invokes the FlatL callback block, and completes the request.

A synchronous native call executed directly on the VM thread (`ffi.call`) MUST
NOT be allowed to synchronously enter a FlatL callback in this first version:
that would block the only thread able to execute the callback. Until the VM can
suspend an in-progress native instruction safely, detect/reject this case with
a stable error rather than deadlocking. This restriction is specific to
synchronous callbacks; ordinary FFI calls without callbacks retain existing
behavior.

`ffi.wait()` must not block the scheduler thread while a callback request is
pending. It must park/yield the owning FlatL task and allow the scheduler to
run callback continuations for that task and other ready tasks. The native
worker remains blocked inside the bridge until the VM continuation completes
or fails.

## Ownership and thread rules

1. The FFI callback trampoline may run on any native thread.
2. The trampoline may copy C arguments into an owned, ABI-neutral request
   payload and enqueue it. It MUST NOT create, inspect, retain, or mutate
   `FlatValue`, VM variables, collections, string pools, or call frames.
3. The callback bridge owns the request payload/result buffers until
   `complete()`; the native invocation owns its waiting stack frame until the
   bridge returns. No transient C pointer may escape the trampoline.
4. The task runtime owns queue admission, task wakeup, task cancellation, and
   mapping a claimed request to a task-local continuation token.
5. The VM owner thread alone converts payload values to `FlatValue`, invokes
   the callback block, converts the final callback return value to the exact C
   result representation, and completes/fails the request.
6. The callback handle pins its signature/closure state for the duration of
   admitted dispatch. Existing v10 close semantics still require the embedding
   to stop new native entries before closing the callback code pointer.

## Required scheduler/runtime contract

The task-native bridge needs a complete request lifecycle, not only terminal
hooks. The eventual API must express these distinct operations (names are
provisional until matched to the existing scheduler naming conventions):

- **submit/wakeup**: publish that a callback request is ready and wake the
  owning task/scheduler without executing FlatL code on the submitting thread;
- **claim**: scheduler owner claims one request and receives its stable token,
  callback id, copied typed arguments, and expected result type;
- **bind continuation**: associate the claimed token with a VM call frame and
  registered FlatL callback block;
- **complete**: publish the callback's final typed return value to the waiting
  native invocation exactly once;
- **fail**: publish panic, cancellation, invalid conversion, VM teardown, or
  callback-close failure exactly once;
- **cancel/drain**: prevent new claims, fail queued requests, and wait for
  claimed requests to reach a terminal state before destroying the bridge.

The current `ffi_callback_complete(user, task_id, request_token)` and
`ffi_callback_fail(...)` hooks can remain the terminal half of this contract,
but their token must be issued by the runtime when a request is claimed. They
must reject unknown, already completed, or wrong-task tokens.

## VM continuation behavior

A claimed callback request creates a dedicated VM call frame with:

- continuation kind `FLAT_TASK_NATIVE_CONTINUATION_FFI_CALLBACK`;
- the runtime-issued request token;
- callback block entry IP;
- converted callback arguments in the normal FlatL call argument slots.

On normal callback-block completion, the VM reads the callback's pending
`ffi.setReturn()` value, applies the signature's return conversion, and calls
`ffi_callback_complete` exactly once. `ffi.setReturn()` does not terminate the
block; the last successful call wins. If no call occurs, use the signature's
zero default (integer/boolean `0`, float `0.0`, pointer `NULL`, void no result).

On panic, failed conversion, cancellation, or VM teardown, call
`ffi_callback_fail` exactly once. A failed callback is not silently converted
to a successful zero result. The continuation frame must be removed from the
VM stack regardless of terminal-hook success, while preserving the original
panic/error reason for normal FlatL error handling.

The callback continuation must not reuse `sync.once` completion semantics.
`sync.once` continues to complete only after its initializer returns normally.

## Wait, reentrancy, and deadlock rules

- `ffi.wait()` parks/yields; it must not spin or sleep on the scheduler thread.
- While a task is parked in `ffi.wait()`, callback requests for its active FFI
  call remain eligible for dispatch.
- Nested callback invocation from within a callback block is not supported in
  the first integrated version unless the scheduler can represent nested
  callback frames without blocking its owner thread. Detect and reject unsafe
  reentrancy rather than deadlock.
- A callback that waits for the same FFI call handle whose worker is currently
  waiting for that callback is a deadlock and must be rejected/documented.
- Cancellation and timeout must wake both the parked FlatL task and the native
  worker. No worker may remain blocked after task/runtime teardown.

## Bounded admission and backpressure

Callback requests need a bounded per-runtime or per-task queue. Queue-full
behavior must be deterministic and observable to the native caller; do not
silently drop a synchronous callback request. The queue capacity and policy
must be configurable or documented. Closing admission rejects new requests;
queued-but-unclaimed requests fail; claimed requests drain through their
continuation terminal hook.

## Test fixture strategy

Use only project-owned C fixture libraries. Do not add runtime test
 dependencies on SQLite, LMDB, libcurl, MariaDB, or other third-party clients.

The fixture should export simple functions that invoke a supplied callback:

1. one callback with two integer arguments and integer return;
2. one callback with float arguments/return;
3. one void callback;
4. a callback invoked from a dedicated native worker thread;
5. a native function invoking the callback multiple times in order;
6. a fixture that attempts nested/reentrant invocation for rejection testing.

FlatL integration tests must prove:

- the callback block executes on the VM owner thread, never the native worker;
- `ffi.wait()` yields while the callback is pending and resumes after completion;
- the native caller receives the exact typed return value;
- multiple `ffi.setReturn()` calls use the last value and do not stop the block;
- no `ffi.setReturn()` uses the documented zero default;
- panic/conversion failure/cancellation wake the native worker with failure;
- callback close/runtime teardown drain active requests without use-after-free;
- callback requests are not lost on queue-full or scheduler wakeup races;
- direct synchronous `ffi.call` callback entry is rejected until safe suspension
  of an active native instruction is implemented.

## Implementation sequence after this design increment

1. Add a task-runtime-owned callback request registry and bounded queue.
2. Add scheduler wakeup/claim integration and task-local request ownership.
3. Add a VM API to push a callback continuation frame with typed arguments.
4. Add return-value storage/conversion and terminal completion/failure paths.
5. Make `ffi.wait()` park and service eligible callback continuations.
6. Add fixture-driven VM tests, then stress cancellation, close, teardown, and
   competing task wakeups.
7. Only after these pass, expose the FlatL-level `ffi.callback()` API as
   integrated functionality in examples/documentation.

## Acceptance criteria

This design increment is complete when the ownership/thread contract, initial
supported execution model, deadlock restrictions, and fixture-driven validation
matrix are explicit. It does not claim that callback blocks are already
callable from C; that claim requires the subsequent runtime/VM implementation
and passing end-to-end tests on the user's Termux environment.
