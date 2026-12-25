# Native module `ffi` — Foreign Function Interface

The optional **Foreign Function Interface (FFI)** module loads an external native
shared library, resolves exported functions, describes their C ABI explicitly,
and invokes them from FlatL.

Declare the module in the source file that uses it:

```flat
use native ffi
```

FFI is a separate facility from FlatL's Native Module/plugin loader. An FFI
library does **not** need to implement a FlatL plugin entry point and does not
register new FlatL native handlers. It exposes ordinary C-compatible symbols
that the program explicitly opens and calls.

## Build and availability

FFI is optional and is disabled in the default build. Enable it for native
builds with `ffi=1`; the build requires libffi development files and
`pkg-config` metadata, or explicit `FFI_CFLAGS` / `FFI_LIBS` overrides.

```sh
make ffi=1 flc -j2
make ffi=1 flvm -j2
```

The FFI API is a native-runtime feature and is not available in the WebAssembly
FlEditor build. The library loader has POSIX (`dlopen`) and Windows loader
backends. The current Termux/Android validation target is Linux/ELF. Exported
symbol enumeration (`ffi.exports`, `ffi.symbolInfo`, `ffi.find`, and
`ffi.hasSymbol`) is specifically implemented for ELF on Linux and Android;
PE and Mach-O enumeration are not implemented. Ordinary symbol resolution
through `ffi.symbol` is a separate loader operation.

## Handles and lifecycle

FFI functions return numeric opaque handles. Treat them as IDs: do not perform
arithmetic on them, manufacture them, or reuse them after closing.

There are four handle kinds:

- **Library Handle** — one public reference to a loaded library generation.
- **Symbol Handle** — a resolved function symbol that pins its library
  generation.
- **Signature Handle** — a parsed C ABI signature.
- **Call Handle** — one asynchronous native invocation and its stored result.

Repeated `ffi.open()` calls for the same canonical library identity while its
generation is open return distinct public handles backed by that generation.
Closing one handle does not close the others. When the final public library
handle closes, that generation is retired. Existing symbol handles and active
calls keep it loaded; a later open can create a new generation while the old
one is still pinned.

A call pins the exact symbol/library generation it uses. It also owns the
prepared ABI call frame and copies the input storage required for `str` and
`cstr` arguments. Therefore a started call remains valid if the program closes
the public signature, symbol, and library handles before waiting for it.

## Library and symbol discovery

### `ffi.open(path)`

Loads the shared library at `path` and returns a Library Handle. The path is
passed to the platform loader; FFI does not guess file extensions or rewrite
paths. Use an explicit path or a loader-supported library search name.

```flat
lib = ffi.open("./libexample.so")
```

A failed load raises a native error and does not return a usable handle.

### `ffi.symbol(lib, name)`

Resolves `name` through the platform dynamic loader and returns a Symbol Handle.
The handle is tied to the library generation from which it was resolved.

```flat
sumSym = ffi.symbol(lib, "example_add")
```

The caller must supply the correct ABI signature separately; symbol lookup does
not inspect C headers or infer a function prototype.

### ELF export metadata

The following APIs enumerate the already-open library's exported ELF dynamic
symbols. They are metadata-only: they do not call a function or make a symbol
callable by themselves.

- `ffi.exports(lib)` — LIST of all discovered exported dynamic symbols.
- `ffi.symbolInfo(lib, name)` — metadata OBJECT for one exact symbol name; an
  unknown name raises `ffi.symbol-not-found`.
- `ffi.find(lib, pattern)` — LIST of entries whose names contain `pattern`
  (case-sensitive substring match).
- `ffi.hasSymbol(lib, name)` — BOOL indicating whether the exact name occurs in
  the enumerated export set.

Each metadata OBJECT has four STRING fields:

| Field | Meaning |
|---|---|
| `name` | ELF dynamic symbol name |
| `kind` | `function`, `object`, or `unknown` |
| `address` | Process address formatted as hexadecimal (`0x...`) |
| `size` | ELF symbol size formatted as unsigned decimal |

Enumeration includes defined, externally visible global/weak dynamic symbols
of supported addressable types. Undefined, local, hidden/internal, TLS, and
other non-addressable entries are excluded. Results are sorted by symbol name.

FlatL has no `if` / `end` syntax. A comparison used as a guard is followed by
an indented local `#or` handler: the handler runs only when the guard is false;
when the guard is true, execution skips that handler and continues in the
containing block. `OK` and `FAIL` are terminal instructions for the block in
which they execute. In the example below, `FAIL` belongs to the generated
indented guard-handler block, while the final `OK` terminates `#main`.

The ELF metadata tables are range-checked against the loaded object's mapped
segments and symbol walks are bounded. FlatL collection capacity also applies:
`ffi.exports()` and `ffi.find()` fail with `ffi.exports.too-many-symbols` rather
than silently truncating a result that exceeds the runtime object/list limit.

```flat
use native ffi
use native obj
use native list

#main
  lib = ffi.open("./libexample.so")
  entries = ffi.exports(lib)
  io.outln(list.len(entries))

  ffi.hasSymbol(lib, "example_add") -> hasSym
  hasSym != true
    io.outln("example_add was not found")
    FAIL

  info = ffi.symbolInfo(lib, "example_add")
  obj.get(info, "kind") -> kind
  obj.get(info, "address") -> address
  io.outln(kind)
  io.outln(address)

  matches = ffi.find(lib, "example_")
  io.outln(list.len(matches))
  ffi.closeLibrary(lib)
  OK
```

The metadata `address` is diagnostic information, not a safe dereferenceable
FlatL pointer. Use `ffi.symbol()` to obtain a callable Symbol Handle.

## C ABI signatures

### `ffi.signature(text)`

Parses an explicit C function signature and returns a Signature Handle. The
grammar is:

```text
result-type(argument-type, argument-type, ...)
```

Whitespace is allowed around type names and separators. An empty argument list
is written `()`. `void` is valid only as the result type, not as an argument.
Unknown types, malformed separators, and trailing text are rejected.

| Type | C ABI meaning | FlatL argument value |
|---|---|---|
| `void` | No return value | Result type only |
| `b` | 8-bit boolean/integer slot | BOOL |
| `s16`, `u16` | Signed/unsigned 16-bit integer | Whole NUMBER |
| `s32`, `u32` | Signed/unsigned 32-bit integer | Whole NUMBER |
| `s64`, `u64` | Signed/unsigned 64-bit integer | Whole NUMBER |
| `sX`, `uX` | Signed/unsigned pointer-width integer (`intptr_t` / `uintptr_t`) | Whole NUMBER |
| `f32`, `f64` | C `float` / `double` | NUMBER |
| `ptr` | Opaque pointer | Numeric address (or zero) |
| `str` | Pointer plus byte length supplied as one pointer argument | STRING |
| `cstr` | NUL-terminated C string pointer | STRING |

Examples:

```flat
addSig = ffi.signature("s32(s32, s32)")
weightSig = ffi.signature("f64(f64, f64)")
textSig = ffi.signature("s32(str, uX)")
nameSig = ffi.signature("uX(cstr)")
factorySig = ffi.signature("ptr(s32, f64, cstr)")
```

`s16`/`u16`, `s32`/`u32`, and `s64`/`u64` use the declared fixed widths.
`sX` and `uX` use the current process pointer width. Inputs outside the
representable range are rejected before conversion; values are not silently
narrowed or wrapped.

### String arguments: `str` and `cstr`

`str` passes the exact FlatL string bytes as one pointer argument. It does not
append a NUL byte and does not pass a length automatically. If the C function
needs a length, declare a second integer argument and pass it explicitly:

```flat
sig = ffi.signature("s32(str, uX)")
call = ffi.start(sym, sig, ["ABC", 3])
```

`cstr` passes a copied, NUL-terminated byte sequence. Embedded NUL bytes follow
normal C-string semantics: the C function sees the prefix before the first NUL.

Both forms are copied into call-owned storage before the worker starts, so the
source FlatL STRING does not need to remain alive until `ffi.wait()` returns.

### Pointers and opaque C structures

`ptr` is an opaque native address represented as a numeric value. FFI does not
inspect the pointed-to memory, infer its layout, or automatically allocate,
free, or transfer ownership of it. Pointer arguments must be valid for the
entire native call. A pointer returned by C remains owned by the native API
unless that API explicitly documents otherwise.

A common safe pattern is to let C allocate a private structure, pass its opaque
pointer to C accessor functions, and call the library's own destructor when
finished. Do not pass C structures by value: aggregate/struct-by-value ABI
support, unions, bitfields, callbacks, and variadic calls are not provided.

Pointer and string-pointer return types (`ptr`, `str`, `cstr`) are returned to
FlatL as numeric addresses. They are not converted into FlatL STRING values
and are not automatically freed. The caller must follow the native library's
ownership and lifetime contract.

## Synchronous callbacks — planned, not yet available

Synchronous C callbacks are being designed as a separate FFI capability. The
planned registration form is:

```flat
callback = ffi.callback("s32(s32, s32)", #onCalculate)

#onCalculate
    c = math.calc('a + b')
    ffi.setReturn(c)
    log.write('Callback continues running')
    d = math.calc('c * 2')
    ffi.setReturn(d)
```

`ffi.setReturn(value)` will set or replace the callback's pending result; it
will not terminate the handler. The handler continues until its block completes
normally, and the last value supplied to `ffi.setReturn()` is then converted
according to the callback's declared C return type. It may be called any number
of times. If the handler completes without calling it, the callback returns
the zero value for that C type: `0` for integer/boolean results, `0.0` for
floating-point results, and `NULL` for pointer results. A `void` callback has
no result value. `ffi.setReturn()` will be valid only inside a synchronous FFI
callback handler.

These semantics are part of the implementation plan; callback registration,
VM dispatch, and callback-aware wait handling are not implemented yet. Do not
use this example as an available API until a later release documents it as
implemented.

## Starting and waiting for calls

### `ffi.start(sym, signature, args)`

Prepares and starts a native call on a worker thread, returning a Call Handle.
`args` must be a FlatL LIST whose length and values match the signature exactly.
Argument count, type, numeric range, and ABI support are checked before the
worker is created.

```flat
sym = ffi.symbol(lib, "example_add")
sig = ffi.signature("s32(s32, s32)")
call = ffi.start(sym, sig, [19, 23])
```

A native call runs outside the FlatL scheduler's ability to forcibly interrupt
its native stack. Do not assume that task cancellation stops a function that is
already executing inside a foreign library.

### `ffi.wait(call)`

Waits until the native function returns and returns the stored result. Calling
`ffi.wait()` more than once is supported and returns the same result. Result
mapping is:

- `void` → FlatL NULL;
- `b` → BOOL;
- integer types → whole NUMBER;
- `f32` / `f64` → NUMBER;
- `ptr`, `str`, `cstr` → numeric pointer address.

The call remains allocated until `ffi.close(call)` is called. Waiting does not
replace explicit close.

### `ffi.close(call)`

Closes a Call Handle. If the function is still running, close waits for it to
finish, joins the worker, and releases call-owned memory and its symbol/library
pin. It does not terminate the native function.

## Releasing handles

Use the matching close function for each handle kind:

| Function | Handle released |
|---|---|
| `ffi.close(call)` | Call Handle; waits for a running call to finish |
| `ffi.closeSymbol(sym)` | Symbol Handle |
| `ffi.closeLibrary(lib)` | Public Library Handle |
| `ffi.closeSignature(sig)` | Signature Handle |

Closing a Signature Handle after `ffi.start()` does not invalidate the call:
the call owns its prepared ABI frame. Closing a Symbol Handle or Library
Handle after `ffi.start()` likewise does not unload code while the call is
active.

Close resources in a predictable order after use:

```flat
ffi.close(call)
ffi.closeSignature(sig)
ffi.closeSymbol(sym)
ffi.closeLibrary(lib)
```

If a call has already completed, it still needs `ffi.close()` to release its
Call Handle. Invalid, stale, or already-closed handles produce an FFI error;
closing a handle twice is not a no-op.

## Complete example

This example assumes a C shared library exports:

```c
int32_t example_add(int32_t left, int32_t right);
```

FlatL program:

```flat
use native env
use native ffi

#main
  env.get("EXAMPLE_LIBRARY") -> libraryPath
  lib = ffi.open(libraryPath)
  sym = ffi.symbol(lib, "example_add")
  sig = ffi.signature("s32(s32, s32)")

  call = ffi.start(sym, sig, [19, 23])
  result = ffi.wait(call)
  io.outln(result) -- 42

  ffi.close(call)
  ffi.closeSignature(sig)
  ffi.closeSymbol(sym)
  ffi.closeLibrary(lib)
  OK
```

The library path is supplied through the environment so the same FlatL source
can use the platform-specific fixture name/path without hardcoding `.so`,
`.dll`, or `.dylib`.

## Errors and diagnostics

FFI reports errors through the normal native error/PANIC path. Examples include
invalid argument counts or types, invalid/stale handles, unsupported signature
ABIs, failed library loads, missing symbols, unsupported export-enumeration
platforms, and oversized export lists. Error details use the `ffi.*` namespace;
exact loader text may include a platform-specific message.

Useful discovery-specific errors include:

- `ffi.symbol-not-found` — exact name absent from the ELF export snapshot;
- `ffi.exports.unsupported-platform` — export enumeration is not implemented
  for the current object format/platform;
- `ffi.exports.too-many-symbols` — the FlatL collection capacity would be
  exceeded.

## Safety notes and limitations

FFI crosses the process trust boundary. A wrong signature, invalid pointer,
incorrect ownership assumption, or buggy native function can corrupt memory,
crash the VM, or compromise the process. Use only libraries you trust and
verify every C declaration against the exact library version and target ABI.

- FFI does not parse C headers, infer signatures, or validate C prototypes.
- In-process native functions cannot be safely force-terminated in general;
  `ffi.close(call)` waits for completion.
- No automatic pointer/string-result ownership or freeing is provided.
- Callbacks are not yet available; see “Synchronous callbacks — planned, not yet available”. Variadic calls, struct-by-value, unions, and bitfield ABI support are also not provided.
- Export enumeration is ELF-only on Linux/Android; it is not PE/Mach-O support.
- FFI is not linked into the WASM/FlEditor runtime.

## Related implementation and tests

- Architecture and lifecycle plans: `plans/FFI1_LIBRARY_MANAGER.md` through
  `plans/FFI14_ELF_SYMBOL_DISCOVERY.md`.
- VM integration tests: `test/cases/mod_ffi/`.
- Standalone library manager, signature, runtime, call, and stress tests:
  `test/ffi/`.
- Build/test commands: `make ffi=1 test-ffi-vm`,
  `make ffi=1 test-ffi-runtime`, `make ffi=1 test-ffi-call`, and
  `make ffi=1 test-ffi-stress`.


## Callback close and active dispatches

Callback close waits for dispatches already admitted to finish. The embedding must stop new native calls through the executable pointer before close; the wait does not revoke stale pointers.
