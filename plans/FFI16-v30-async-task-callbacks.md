# FFI16-v30 — Asynchronous task callbacks

## Goal

Add fire-and-forget C callbacks that publish their arguments through the existing
FlatRuntime event broker and are dispatched to FlatL handlers with `task.spawnFor`.
No separate callback queue, bridge, or scheduler is introduced.

## API

- `ffi.callbackWithTask(signature)` creates a `void` callback and returns its
  callback/source handle.
- `ffi.callbackCode(callback)` returns the native closure pointer as an integer
  suitable for an FFI `ptr` argument.
- `task.spawnFor(callback, 'ffi', 'callback', #handler, options?, ...)` subscribes
  to callback events. The handler receives one list containing the C callback
  arguments, followed by any bound arguments.
- `ffi.closeCallback(callback)` cancels matching subscriptions and destroys the
  callback closure after dispatches already admitted to the trampoline drain.

## Dispatch

The libffi trampoline runs on the calling C thread. It creates producer-local
FlatL value pools, converts scalar callback arguments, builds one list payload,
and calls `flat_runtime_event_publish(runtime, callback_id, "ffi", "callback", ...)`.
The event broker deep-copies the payload and wakes the existing scheduler. The
trampoline never accesses VM variables, bytecode, or scheduler-owned pools.
The scheduler then dispatches the event through the existing `task.spawnFor`
subscription machinery.

## Argument mapping

- `bool` -> FlatL boolean.
- `s16/u16/s32/u32/s64/u64/sX/uX` -> FlatL integer number.
- `f32/f64` -> FlatL decimal number.
- `ptr` -> unsigned pointer-sized numeric value.
- `cstr` -> copied FlatL string (maximum 1 MiB); NULL -> null.
- `str` -> opaque pointer number because callback signatures do not carry a length.

Task callbacks require a `void` result. Synchronous result-producing callbacks
remain separate. The native producer never blocks waiting for FlatL; if the
subscriber queue rejects an event, that event is dropped. Use `dropOldest` or
`dropNewest` for fire-and-forget callback subscriptions.

## Lifecycle boundary

The owner must stop the C library from starting new calls through the callback
pointer before calling `ffi.closeCallback`. v30 drains callback dispatches that
have entered the trampoline and cancels broker subscriptions. Full concurrent
unregister/close admission hardening and broader stress coverage are reserved
for v31.

## Validation

`mod_ffi#12` invokes the callback from the asynchronous native call worker and
verifies that `task.spawnFor` receives both scalar arguments on the VM scheduler.
Run `make ffi=1 test-ffi-vm` and the existing FFI regression targets.
