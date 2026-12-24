# FFI11 — ABI and Platform Compatibility

## Scope

FFI11 adds platform-aware VM fixture loading and native-width integer ABI coverage.

## Platform fixture selection

`make ffi=1 test-ffi-vm` builds the fixture with a platform-specific name:

- Windows: `bin/flat_ffi_test.dll` (`-shared`)
- macOS: `bin/libflat_ffi_test.dylib` (`-dynamiclib`)
- Linux/Android: `bin/libflat_ffi_test.so` (`-fPIC -shared`)

The Makefile passes the selected relative path as `FLAT_FFI_TEST_LIBRARY` to
`bin/run_tests`. FlatL programs use `env.get('FLAT_FFI_TEST_LIBRARY')` and pass
the resulting explicit path to `ffi.open()`. The FFI API itself does not guess
extensions or rewrite library paths.

## ABI coverage

`mod_ffi#6` exercises `sX(sX, sX)` and `uX(uX, uX)` using C `intptr_t` and
`uintptr_t` functions. This checks that the libffi descriptor width and the
FlatL conversion path agree with the native pointer-sized integer width.

## Validation status

The implementation and build rules are prepared for Windows, macOS, Linux, and
Android. Runtime validation must be performed on each available target. In
particular, successful compilation of a Windows DLL or macOS dylib must be
confirmed on those toolchains; this stage does not claim those external builds
have already been executed.
