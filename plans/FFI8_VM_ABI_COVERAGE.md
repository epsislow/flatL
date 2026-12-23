# FFI8 — VM ABI coverage and lifecycle regression tests

## Goal

Expand VM-level coverage after FFI7 fixed the independent native-dispatch
guard. This stage is test-focused: preserve the public `ffi` API and the
signature grammar established in FFI3.

## Added coverage

- `u32(u32, u32)`: unsigned 32-bit argument and result conversion.
- `b(b)`: FlatL boolean argument and ABI byte result conversion.
- `f64(f64, f64)`: floating-point argument and result conversion.
- `s32(str, uX)`: `str` is one pointer ABI argument; the byte length is a
  separate explicit argument in the declared position.
- `uX(cstr)`: `cstr` is one NUL-terminated pointer ABI argument.
- `b(ptr)`: pointer argument conversion and null-pointer behavior.
- Lifetime regression: start a call, close the public Symbol Handle and
  Library Handle, then wait for the call result. The call's internal symbol
  pin must keep the loaded generation alive until the call is closed.

## Compatibility constraints

- `str` must not append an implicit length argument.
- `cstr` must be NUL-terminated for the duration of the call.
- Handles remain numeric opaque IDs at the FlatL level.
- Signature, Symbol, Library, and Call handles remain independently closed.
- No changes to FFI1–FFI7 lifecycle contracts, task cancellation, or
  in-process force termination behavior.
- No `pthread_cancel`, `TerminateThread`, or equivalent thread termination.

## Validation

On a Termux environment with libffi installed:

```sh
make ffi=1 flc -j2
make ffi=1 flvm -j2
make ffi=1 test-ffi-vm
```

The `mod_ffi` suite should report four passing cases. Also retain the existing
standalone regression targets:

```sh
make ffi=1 test-ffi-call
make test-ffi-library-manager
make test-ffi-signature
```

This stage is not considered environment-validated until those commands are
run by the user on the target environment.
