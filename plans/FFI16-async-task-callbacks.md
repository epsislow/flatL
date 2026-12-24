# FFI16 — Asynchronous task callbacks

## Goal

Provide `ffi.callbackWithTask(topic, "task.topic", event, signature)` so a native C callback can publish its arguments as a FlatL task event without executing FlatL code on the native caller's thread and without waiting for a FlatL handler to finish.

This is a separate callback mode from `ffi.callback()`. It is not a synchronous callback with its return value ignored: its contract is event publication, not a result returned to C.

## Agreed public API

```flat
callback = ffi.callbackWithTask(topic, "task.topic", event, "void(s32, ptr)")
```

The arguments are:

1. `topic` — an existing task topic handle/source identifier.
2. `"task.topic"` — the task topic source kind.
3. `event` — event name to publish.
4. `signature` — C callback ABI signature, parsed using the existing FFI signature grammar.

The callback handle owns the native trampoline and the information needed to publish to the selected topic/event. The topic and event are not owned by FFI; their lifecycle remains with the task/topic system.

## Decisions already agreed

1. **No userdata/context parameter in `ffi.callbackWithTask()`.** Application context belongs to each subscriber, not to the native callback registration.
2. **C callback payload contains only C callback arguments.** For example, a native callback `void on_message(int value, void *userdata)` publishes `[value, userdata]` (subject to safe pointer conversion/copy rules).
3. **Subscriber-specific extra arguments are appended by `task.spawnFor()`.** Example:

   ```flat
   task.spawnFor(topic, "task.topic", event, #onMessage, sharedChannel, database)
   ```

   The handler receives the callback payload followed by the subscriber's own extra arguments:
   `[value, userdata, sharedChannel, database]`.
4. **FFI owns the C ABI boundary.** It owns `ffi_cif`, closure/trampoline memory, callback handle state, signature metadata, and native callback lifetime pins.
5. **Task owns event semantics.** The task subsystem owns topic validation, event fan-out, subscription queues, overflow policy, subscriber scheduling, and appended subscriber arguments.
6. **No FlatValue or VM operations on arbitrary native threads.** The trampoline must copy/convert callback arguments into a bounded native-safe payload and enqueue it. A VM/runtime-owned execution context drains the queue, constructs FlatValues, and calls the existing task-topic event publication path.
7. **Never retain transient C pointers.** Pointer arguments must be copied into owned payload storage before the trampoline returns, or converted under an explicit documented pointer policy. Unknown-length pointers cannot be copied safely and must be rejected or represented as opaque numeric pointer values only when the signature/registration explicitly allows that.
8. **Asynchronous means no callback result.** The supported callback return type is `void` for the first implementation. Non-void callback signatures must be rejected until a clear native return contract exists.
9. **Bounded queue and backpressure are mandatory.** Queue capacity and overflow behavior must be explicit. The first implementation should use a bounded queue and a deterministic failure/drop policy; it must not block an arbitrary native thread waiting for task subscribers to run.
10. **Callback close is safe with in-flight native calls.** Closing the public callback handle prevents new accepted work but does not free trampoline/context memory until active trampoline entries have left. Queued events already copied into the runtime queue follow a documented drain-or-discard policy during shutdown.
11. **No optional third-party test dependencies.** Tests use repository-owned C fixture libraries that invoke callbacks from the calling thread and from native worker threads.

## Ownership and data flow

1. Native library calls the libffi trampoline.
2. Trampoline validates admission and pins the callback handle.
3. Arguments are marshalled into a callback-owned payload. Pointer payloads follow the explicit copy/opaque-pointer policy above.
4. Payload is appended to a bounded native queue under a short lock; the trampoline returns immediately to C.
5. A runtime/VM-owned safe point drains queued payloads.
6. The drain path converts payloads into FlatValues using the task's valid collection/string/file pools.
7. It publishes the event through the existing task-topic event publication path (`task.topic`), preserving normal subscription fan-out and queue policy.
8. `task.spawnFor()` handlers receive event payload first and their own extra arguments afterward.

## Implementation sequence

### A. Payload representation and marshalling
- Define a versioned, length-checked payload representation.
- Support scalar integer, boolean, and floating-point arguments first.
- Define pointer handling explicitly; do not dereference arbitrary pointers without a length/ownership contract.
- Reject unsupported ABI types and non-void returns at registration time.

### B. Native queue and trampoline
- Add a bounded MPSC-safe queue suitable for callbacks from multiple native threads.
- Keep trampoline work bounded: marshal, enqueue, signal/wake, release active pin, return.
- Define queue-full behavior and counters/error reporting.

### C. Runtime/task integration
- Drain on a runtime-owned safe point, never inside the arbitrary native callback thread.
- Publish using the existing `task.topic` event path.
- Reuse the task system's existing subscriber queue/overflow policy; do not create a parallel scheduler or subscriber mechanism in FFI.
- Verify how the runtime wakes an idle scheduler when a callback enqueues an event.

### D. Lifecycle and shutdown
- Pin callback registration during trampoline entry.
- Close admission before teardown; wait for active trampoline entries.
- Decide and test whether already-enqueued payloads drain or are discarded on callback close and runtime shutdown.
- Ensure topic close/invalid topic errors are reported through diagnostics without unwinding through C.

### E. Tests
- C fixture invokes a callback with scalar arguments and verifies event payload order.
- Subscriber extra arguments are appended exactly by `task.spawnFor()` and are not injected by FFI.
- Callback from a native worker thread never executes FlatL code on that worker.
- Multiple concurrent producers, queue-full policy, close while active, runtime shutdown, invalid/closed topic, and pointer lifetime cases.
- Verify the callback returns promptly and does not wait for subscribers to finish.

## Explicit non-goals for the first async implementation

- Returning a value from the FlatL task handler to the C callback.
- Automatically copying arbitrary pointer graphs or NUL-terminated strings without an explicit length/ownership contract.
- Adding a new task scheduler or duplicating `task.spawnFor()` behavior inside FFI.
- Making synchronous `ffi.callback()` and asynchronous `ffi.callbackWithTask()` share the same execution semantics.

## Dependencies and ordering

The synchronous callback and asynchronous task callback share the libffi trampoline/lifecycle foundation, but their dispatch contracts differ. The async queue can be developed independently of synchronous VM reentrancy. Runtime wakeup and event publication must use the existing task subsystem. The implementation must inspect and preserve the current `task.topic` validation, event queue capacity, overflow, and shutdown behavior.

## Status

Design decisions captured. No `ffi.callbackWithTask()` implementation is claimed by this plan yet.
