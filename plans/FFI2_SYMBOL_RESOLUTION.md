# FFI2 — Symbol Resolution

## Goal

Add C-level symbol lookup on top of the FFI1 Library Manager. This stage does not add FlatL language syntax, C signature metadata, argument marshalling, or function invocation.

## API

```c
FlatFfiSymbolHandle symbol;
ffi.symbol(library, "function_name")
ffi.symbolAddress(symbol)   // internal C boundary for the later call layer
ffi.close(symbol)
```

The C API is exposed as `flat_ffi_symbol_open`, `flat_ffi_symbol_address`, and `flat_ffi_symbol_close`. Symbol handles are opaque monotonically increasing IDs, separate from Library Handles.

## Lifetime decision

- Symbol lookup is accepted only through a valid Library Handle whose generation is `OPEN`.
- A successful Symbol Handle independently pins the exact library generation.
- Closing the Library Handle retires its generation when it was the last public Library Handle, and prevents further symbol lookup through that handle.
- Already-resolved Symbol Handles remain valid while their own handles are open, including after the library generation becomes `RETIRED`.
- Closing a Symbol Handle releases its generation pin. A retired generation unloads only after both active invocation pins and symbol pins reach zero.
- A Symbol Handle is closed independently; repeated close and stale lookup fail deterministically.
- Symbol addresses are borrowed pointers. They must never be cached beyond the Symbol Handle lifetime or used after `flat_ffi_symbol_close`. Future invocation code must hold the Symbol Handle (or acquire an invocation pin) for the entire call.
- Symbol Handles are manager-scoped and must be closed before manager destruction, just like invocation pins must be released.

This explicitly chooses independent symbol lifetime over implicit ownership by the original Library Handle. It makes pointer validity observable and prevents the library from unloading while a resolved pointer is still owned by the caller.

## Platform lookup

- POSIX: `dlsym` with `dlerror` checked to distinguish lookup failure.
- Windows: `GetProcAddress`.
- The public header exposes only `void *` addresses and opaque IDs, not platform loader types.
- This is a C boundary only; conversion of data/function pointers to callable typed function pointers is deferred to FFI3/FFI4 and must be audited per platform.

## Tests

- Resolve a known exported symbol (`cos` on POSIX, `GetCurrentProcessId` on Windows).
- Reject a missing symbol and leave the output handle zero.
- Retrieve a non-NULL address.
- Retire the library while a symbol handle remains open; address retrieval still succeeds.
- Closing the symbol releases its pin; repeated close fails.
- Existing FFI1 sharing, retirement, reopen and concurrency stress tests continue to pass.

## Non-goals

- No VM module registration or `use ffi` syntax.
- No signatures, type descriptors, marshalling or function invocation.
- No automatic symbol caching or aliasing. Each successful lookup returns a distinct handle.
- No change to Native Modules / Native Executor / plugin host.

## Checkpoint

Host validation: `sh test/ffi/run_library_manager.sh` and `make test-ffi-library-manager` pass after adding symbol lifetime and missing-symbol coverage. Termux validation is pending.
