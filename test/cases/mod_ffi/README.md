# FFI VM tests

The VM-level suite is enabled with `make ffi=1 test-ffi-vm`. The target builds
`bin/libflat_ffi_test.so` from `fixture.c` and then runs the `mod_ffi` suite.

Coverage currently includes:
- `s32` arguments/results and repeatable `ffi.wait()`;
- `u32`, `b`, and `f64` scalar ABI conversions;
- `str` as one pointer argument with an explicit length supplied separately;
- `cstr` as one NUL-terminated pointer argument;
- `ptr` arguments;
- call-owned library pinning after the public symbol and library handles close.

The fixture target currently covers POSIX/Termux. Windows DLL fixture support
remains a separate build-validation task.
