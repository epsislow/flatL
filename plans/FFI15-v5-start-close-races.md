# FFI15-v5 — `ffi.start()` versus symbol/library close

**Baseline:** FFI15-v4 (user-validated).

## Scope

Add an end-to-end concurrency regression for `flat_ffi_call_start()` racing
`flat_ffi_symbol_close()` and `flat_ffi_library_close()`. No public API or
runtime behavior changes are intended.

## Required outcomes

- If call start obtains a symbol-generation pin first, the call handle is
  published, the native call completes with the expected result, and closing
  the call releases the final pin.
- If symbol close wins, call start fails with `ffi.invalid-or-closed-symbol`
  and publishes no call handle.
- Symbol close and library close both succeed regardless of ordering.
- After every iteration, no open/retired generation, public library handle,
  or active pin remains.

The regression synchronizes three threads and repeats 96 iterations. It is
POSIX/pthread-specific; the Make target reports a skip on Windows, matching
other existing pthread-only FFI regressions.

## Validation

The source-level patch was reviewed. The current build container lacks the
libffi development files required by `make ffi=1`, so compilation and runtime
execution are pending user validation on Termux/another configured host.
