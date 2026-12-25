# FFI16-v22 — Standalone runtime test link isolation

## Change

The standalone `test-ffi-runtime` executable exercises `FlatFfiRuntime` with
`flat_ffi_runtime_init()`, which has no owning `FlatRuntime`. FFI16-v21 added
optional runtime activity hooks to `flat_ffi_runtime.c`; their adapter symbols
are therefore referenced by the object even when the standalone test does not
activate them.

This increment adds test-only, fail-closed definitions of the generic runtime
activity functions to the standalone test link. The test continues to exercise
the real FFI runtime, call manager, and libffi implementation. The stubs return
failure if accidentally invoked, so the standalone test cannot silently
pretend that an owning runtime exists.

The production VM build continues to link the real implementations from
`src/common/flat_runtime.c`. No production runtime or FFI behavior changes.

## Validation status

The reported Termux failure is a link dependency omission in the standalone
test runner. Validate with `make ffi=1 test-ffi-runtime`, then rerun the
previous FFI16-v21 regression commands. This patch itself has not been run on
Termux by the author.
