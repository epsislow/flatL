# FFI4 — Call Handles

## Goal

Provide asynchronous native calls with explicit, numeric call handles. FFI4
uses the platform default C ABI through libffi and a dedicated worker thread
per call. It does not expose unsafe forced thread termination.

## Language-level API

```flat
lib = ffi.open("libexample.so")
sym = ffi.symbol(lib, "login")
sig = ffi.signature("b(str, str, s32, s32)")
call = ffi.start(sym, sig, [name, password, sizeA, sizeB])
result = ffi.wait(call)
ffi.close(call)
```

`sym`, `sig`, and `call` are numeric opaque handles, not FlatL objects.
Library, symbol and signature are independent resources. A symbol can be used
with multiple signatures; a signature can be used with multiple symbols. The
association occurs only in `ffi.start()`.

## Call lifecycle

- `ffi.start()` validates arity and argument types, takes an atomic symbol pin,
  copies all scalar argument values into call-owned storage, prepares the
  libffi call interface, creates the call handle, and starts the worker.
- `ffi.wait()` may be called repeatedly. It blocks until completion and
  returns the same stored result/error on every subsequent call.
- `ffi.close()` waits for a running call, then releases the call handle and all
  call-owned resources. It is safe after either successful or failed calls.
- FFI4 has no `forceClose()` and never uses `pthread_cancel`, `TerminateThread`,
  or equivalent arbitrary thread termination.

## Lifetime and concurrency

The worker owns its copied argument frame. A `FlatFfiSymbolPin` is acquired
atomically with the symbol address before the worker starts and released only
after the native function returns. Thus `symbol_close()` and library close do
not unload code that is currently executing. Signature metadata is copied into
the call frame; destroying the public signature handle cannot invalidate an
active call.

`ptr` arguments and pointer results are borrowed. Their pointee lifetime
remains the caller's responsibility. `str` is one pointer argument without an
implicit NUL or length; `cstr` is one pointer argument with a guaranteed
terminator. Temporary `cstr` storage remains alive until the call returns.
Pointer and string results are borrowed and are never freed by FFI.

## ABI mapping

Use libffi `ffi_prep_cif()` and `ffi_call()`; do not implement platform-specific
register/stack calling sequences. Fixed-width integers map to exact-width C
storage, `sX`/`uX` to native pointer-width signed/unsigned integer storage,
`f32`/`f64` to float/double, and `ptr`/`str`/`cstr` to pointer ABI values.
`b` is normalized to 0 or 1 and uses the agreed one-byte C ABI representation.

## Threading

Use pthreads on POSIX and CreateThread/WaitForSingleObject on Windows. The
worker stores the result and completion status under the call's synchronization
primitive before signalling completion. The call object remains valid until
`ffi.close()` has joined/waited for the worker.

## Boundaries

- No forced cancellation of an in-process native function.
- No isolated worker process; that is FFI5.
- No callbacks, variadic calls, structs/unions or custom calling conventions.
- No implicit ownership transfer for pointer results.
- No change to FlatL task cancellation or existing worker shutdown contracts.
- The C call engine is standalone first; FlatL module registration is a later
  integration step unless the implementation explicitly adds it.

## Dependency and validation

Build requires libffi development headers and library. Use `make ffi=1`; the
Makefile discovers the installation through `pkg-config libffi`. For unusual
installations, override `FFI_CFLAGS` and `FFI_LIBS` on the make command line.
Termux: `pkg install libffi`; Ubuntu/WSL: `sudo apt install libffi-dev`; MSYS2
UCRT: `pacman -S mingw-w64-ucrt-x86_64-libffi`. The default `make ffi=0`
build has no libffi dependency.

## Implementation notes

The standalone C call engine is implemented in `flat_ffi_call.h/.c`. It uses
numeric `FlatFfiCallHandle` values, owns copied scalar argument frames, pins
the resolved symbol generation before starting the worker, and retains that pin
until `ffi.close()` releases the completed call. Concurrent `wait()` operations
are protected against a racing `close()`; callers must not destroy the manager
until all public call handles have been closed.

The C-string marshaller makes a temporary NUL-terminated copy. `str` passes
only the supplied data pointer and does not append a length parameter; the
caller must keep its backing bytes alive until the call completes. Pointer
arguments and pointer results are borrowed. `wait()` copies the stored result
union; for pointer results, the pointed-to memory remains owned by the callee
or its documented API.

Build integration is optional: `make ffi=0` excludes the FFI sources and
libffi dependency; `make ffi=1` adds the call engine and discovers libffi using
`pkg-config`. `FFI_CFLAGS` and `FFI_LIBS` may be overridden for non-standard
installations. The language-level `ffi` module registration and numeric
signature-handle registry are separate runtime integration work; this slice
provides the C call engine and does not yet expose the FlatL syntax directly.
