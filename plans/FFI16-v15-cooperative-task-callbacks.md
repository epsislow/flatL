# FFI16-v15 — Cooperative Task callbacks with C-side rendezvous

## Decision

Replace the proposed same-thread synchronous VM re-entry path with a callback rendezvous executed through the existing FlatL Task Scheduler.

A native C function that may invoke a FlatL callback must run on an FFI worker thread. The C callback trampoline copies its arguments into an FFI-owned request, publishes that request for scheduler dispatch, and waits on a native synchronization primitive. It must not access `VmState`, `FlatValue`, VM pools, or execute FlatL bytecode.

The scheduler converts the copied arguments into FlatL values and dispatches the configured `task.topic` event using the existing `task.spawnFor()` subscription machinery. The handler calls `ffi.setReturn(value)` to complete the specific callback request. The C trampoline wakes and returns that typed value to the library. The C function continues and eventually completes; the initiating FlatL task obtains the external function result through `ffi.wait()`.

## Execution flow

1. FlatL starts an external call. The native function runs on an FFI worker thread.
2. The initiating FlatL task waits for the external call using a cooperative wait registration. Its VM instruction yields; it does not block the scheduler thread.
3. The external C function invokes its callback.
4. The FFI trampoline copies callback arguments into native-owned storage, enqueues a bounded callback request, signals scheduler work, and waits for that request's completion. It does not construct `FlatValue` objects or call Task APIs that require VM-owned pools.
5. The scheduler drains pending FFI callback requests, converts the copied arguments on a scheduler thread, and publishes them through the existing topic/event path.
6. The existing `task.spawnFor()` machinery creates a normal handler task. The handler may call `ffi.setReturn(value)`; this completes the matching request and signals the waiting C thread.
7. The C callback returns the typed result. The external C function continues and returns its final result.
8. FFI publishes external-call completion and wakes the initiating FlatL task. `ffi.wait()` resumes and returns the external function result (or reports its error).

## Important distinction: two independent waits

- The C callback thread waits for the FlatL callback handler to finish. A native mutex/condition variable or equivalent is appropriate here.
- The FlatL task waits for the external C function to finish. This must use the existing cooperative Task wait/yield mechanism; it must never block the VM scheduler thread with `pthread_cond_wait()`.

The callback request completion and external-call completion are separate states and separate wakeups. A callback may complete while the external function continues doing more work.

## Scheduler integration requirements

The existing task runtime already supports cooperative WAITING state, retrying native instructions, topic events, and `spawnFor()` handler dispatch. FFI must reuse these facilities.

The source audit identified a required runtime change: `flat_runtime_schedule()` currently stops when it has no runnable task (apart from existing timer handling). A callback-capable external call can leave all FlatL tasks waiting while a native worker is still able to publish a callback request. The runtime therefore needs an explicit count/state for pending FFI work and a scheduler wake signal. In cooperative single-scheduler mode, the scheduling loop must remain alive while such external work can still produce runnable callback tasks or complete waiting calls. It must sleep without holding the scheduler mutex and wake when FFI enqueues a callback or completes a call. Worker-pool mode must use the same wake path.

This is not a second scheduler and does not require a VM worker pool. It is an extension of the existing scheduler's notion of externally pending work.

## Thread ownership and data rules

- C callback trampolines may run on arbitrary native threads.
- Trampolines may only use FFI-owned native memory, synchronization, and bounded queues.
- Trampolines must not access `VmState`, `FlatNativeCtx`, `FlatValue`, collection/string pools, or task subscription structures.
- Pointer callback arguments cannot be queued as borrowed pointers. Their payload representation must be copied according to the callback signature and an explicit pointer-copy policy before the C callback returns. Unsupported borrowed pointer forms must fail registration or callback dispatch deterministically.
- Scheduler-side code performs all FlatL value construction and event publication.
- Do not hold FFI queue/request locks while invoking the FlatL handler.
- Every callback request has a unique request ID and a single terminal transition (completed, failed, cancelled, or timed out).
- Multiple simultaneous callbacks and multiple external calls must not cross-deliver results.

## API direction

Keep the agreed conceptual API:

```flat
callback = ffi.callbackWithTask(topic, "task.topic", event, "s32(s32, s32)")
task.spawnFor(topic, "task.topic", event, #onCalculate)

call = ffi.start(library, "process", signature, args)
result = ffi.wait(call)
```

Inside the handler:

```flat
#onCalculate
    result = math.calc('a + b')
    ffi.setReturn(result)
```

`ffi.callbackWithTask()` receives only the topic, source kind, event name, and C signature. Application-specific subscriber context remains in the extra arguments to `task.spawnFor()` and is appended by the existing task machinery.

`ffi.setReturn()` is valid only while executing a handler associated with an active FFI callback request. It sets/replaces the pending typed result; the last call wins. If the handler completes without calling it, the callback returns the C type's zero value (integer/boolean 0, float 0.0, pointer NULL; void has no result). Handler failure, panic, invalid conversion, timeout, or cancellation must complete the request as an error rather than silently pretending success.

The exact public signature and error propagation syntax must be finalized against the existing FFI call/symbol API before implementation.

## Main/root task behavior

A root FlatL program is itself scheduled as a task. Therefore it may start a callback-capable external call and cooperatively wait for it; the scheduler can run the callback handler task while the root task is WAITING. No special prohibition on starting callback-capable calls from the root task is needed, provided the host uses the managed scheduler loop that remains alive for pending FFI work.

A direct standalone VM invocation that bypasses the managed Task runtime cannot support this callback mode and must reject it clearly.

## Failure, lifecycle, and backpressure

The callback manager participates in the existing `FlatShutdownCoordinator`;
it does not own a parallel shutdown mechanism. Runtime activity leases gate
STOPPED and destruction in both DRAIN and CANCEL. DRAIN rejects new calls but
allows accepted callbacks to dispatch and finish. CANCEL rejects new work,
cancels pending callback requests, wakes C threads waiting for results, stops
native producers, and releases leases only after no callback can enter. The
runtime must not forcibly discard leases or destroy callback contexts while a
native producer may still hold their pointers.

Before public API exposure, define and test:

- bounded callback queue capacity and deterministic overflow behavior;
- callback request timeout/cancellation and C-side wakeup;
- handler panic/failure and invalid `ffi.setReturn()` conversion;
- external function failure while a callback is pending;
- multiple callback invocations from one C call and from multiple C calls;
- callback/library/runtime close while calls or callback requests are active;
- graceful DRAIN while a C callback thread is waiting;
- forced CANCEL while a C callback thread is waiting, including wakeup and
  native producer quiescence before lease release;
- stale callback pointer entry after close (must follow the existing FFI callback lifecycle contract; close alone cannot revoke arbitrary stale C pointers);
- pointer argument copying and ownership;
- scheduler idle/wakeup races and lost-wakeup prevention.

No callback or call lock may be held while running FlatL handler bytecode.

## Test strategy

Use repository-owned C fixture libraries only. Fixtures must cover:

- C function invoking one callback and returning its result;
- multiple sequential callbacks in one external call;
- concurrent callback invocations from native worker threads;
- callback result influencing subsequent C computation;
- external function completion after callback completion;
- queue saturation, timeout, cancellation, handler failure, and teardown.

Tests must run both with the default cooperative single-scheduler runtime and with the native worker scheduler mode where supported. WASM must be tested separately because it has no native FFI worker threads; callback-capable native FFI is unavailable there unless a distinct host bridge is designed.

## Supersession

This design supersedes the initial same-thread callback direction in `FFI16-v1-synchronous-callbacks.md` and the restriction recorded in `FFI16-v13-sync-callback-scope.md`. Those files remain historical decision records; implementation status must point to this plan.

## Progress

- Source audit confirmed that `task.wait()` cooperatively marks a task WAITING and returns through the VM yield path.
- Source audit confirmed that `task.spawnFor()` event handlers are dispatched as normal tasks by the existing scheduler.
- Source audit confirmed that callback/event payloads must be converted on a scheduler thread; the existing WebView event path follows this pattern by queueing native JSON and constructing FlatValues later.
- Source audit found a required scheduler-liveness gap: in single-scheduler mode, `flat_runtime_schedule()` exits when no runnable task remains. Pending FFI work must keep the managed scheduling loop alive and provide a lost-wakeup-safe wake path.
- No public callback API or FFI-to-Task runtime bridge is implemented in this increment.
- Runtime liveness support is implemented in FFI16-v16; FFI16-v17 aligns its lease lifetime with both DRAIN and CANCEL. Callback request enqueue/dispatch remains future work.

## Acceptance criteria

- No same-thread VM re-entry is used.
- No foreign native thread accesses VM state or FlatL values.
- C callback threads wait for handler completion and receive correctly converted results.
- Initiating FlatL tasks wait cooperatively and do not block the scheduler thread.
- The scheduler remains alive while pending FFI work can still produce callback or call-completion events.
- Root-task and child-task callers both work under the managed runtime.
- Existing FFI15 and FFI16 foundation tests remain green.


## Shutdown integration update (FFI16-v18)

The existing FlatRuntime shutdown coordinator now distinguishes DRAIN from
CANCEL and is polled repeatedly by shutdown status. Callback worker ownership
and leases must follow `plans/FFI16-v18-shutdown-coordinator-modes.md`; do not
force-close accepted calls during DRAIN or release leases before native
producers are quiescent.

## Shutdown coordinator ownership note

`FlatShutdownCoordinator` is owned by `FlatRuntime`, while `FlatFfiRuntime`
is owned per `VmState`. Future FFI participation must account for every VM
owned by a runtime and must unregister safely before VM teardown. Do not
register one assumed-global FFI pointer. Core runtime/coordinator builds must
remain independent of libffi (`ffi=0`). A participant request or poll error
is not successful quiescence and must keep runtime destruction blocked.

> FFI16-v20 note: external callback work must be represented by a participant whose context outlives pending shutdown. Coordinator participants can be detached only before shutdown or after confirmed completion.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
