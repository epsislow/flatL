# FFI VM tests

The VM-level suite is enabled with `make ffi=1 test-ffi-vm`. The target builds
`bin/libflat_ffi_test.so` from `fixture.c` and then runs the `mod_ffi` suite.
The current fixture target is POSIX/Termux; Windows DLL fixture support will be
added with the Windows FFI build validation.
