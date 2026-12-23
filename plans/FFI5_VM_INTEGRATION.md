# FFI5 — VM integration

FFI5 exposes the FFI4 call engine to FlatL as a built-in native module. The
module is optional and is compiled only with `make ffi=1`; `make ffi=0` keeps
FlatL independent of libffi.

## Build configuration

- `make ffi=0`: FFI natives are unavailable and the VM has no libffi dependency.
- `make ffi=1`: Makefile discovers libffi using `pkg-config`; `FFI_CFLAGS` and
  `FFI_LIBS` can override the discovered flags.
- The VM runtime owns a separate `FlatFfiRuntime` per VM execution.

## FlatL API

```flat
lib = ffi.open("library-path")
sym = ffi.symbol(lib, "function-name")
sig = ffi.signature("s32(s32, s32)")
call = ffi.start(sym, sig, [10, 20])
result = ffi.wait(call)
ffi.close(call)
ffi.closeSignature(sig)
ffi.closeSymbol(sym)
ffi.closeLibrary(lib)
```

All public handles are numeric IDs, never exposed C pointers. A signature is
independent of a symbol and is associated with it only by `ffi.start()`.

`ffi.wait()` is repeatable and returns the same stored result. `ffi.close()`
waits for a running call and joins its worker; it does not forcibly terminate
native code. The call pins its symbol/library generation until completion.

Additional explicit resource release functions:

- `ffi.closeSignature(sig)`
- `ffi.closeSymbol(sym)`
- `ffi.closeLibrary(lib)`

`ffi.start()` accepts a FlatL list for arguments. Numeric values are range
checked against the declared ABI type. `str` is one pointer argument with
call-owned copied bytes and no implicit length; `cstr` is copied and NUL
terminated. `ptr` is represented as an integer address and must be used only
when the caller has a valid native pointer value.

## Tests

- `test/ffi/`: C-level library, signature, symbol pin, and call-engine tests.
- `test/cases/mod_ffi/`: FlatL-level native module tests.
- `make ffi=1 test-ffi-vm`: builds a small native fixture and runs the VM suite.

## Safety and lifecycle

The FFI runtime is per VM. VM teardown waits for all outstanding calls through
the call manager before releasing signatures and library generations. There is
no `forceClose()` in this stage. In-process native code cannot safely be
forcibly stopped; isolated execution is a later stage.


## FFI7 correction — independent native dispatch

The FFI native dispatch block must be guarded only by `FLAT_WITH_FFI`, not nested inside the DBMAR build guard. This allows FFI to work in builds where DBMAR is disabled. The VM API smoke test uses `callid` rather than the reserved `call` token.
