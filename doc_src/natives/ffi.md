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

When an FFI call is started from a VM owned by `FlatRuntime`, the call worker
holds a generic runtime activity lease. The lease is released after the native
function returns, even if the FlatL program never calls `ffi.wait()`. This keeps
the runtime alive while native code may still be executing and allows the
existing scheduler wake-up path to observe completion. During runtime shutdown,
new calls are rejected; already-started native calls are allowed to finish.
The runtime registers these leases as the generic `external-activity`
participant in `FlatShutdownCoordinator`; its poll completes only after all
accepted workers release their leases. DRAIN closes admission and waits.
CANCEL escalates shutdown but does not claim to interrupt arbitrary C code, so
it also waits for accepted leases to drain. The runtime-owned `FlatFfiRuntime`
keeps a non-owning pointer to its `FlatRuntime`; therefore the embedding must
destroy the FFI runtime before destroying its owner runtime, even after the last
worker lease has been released. Standalone VMs that are not owned by
`FlatRuntime` retain standalone FFI behavior without a runtime lease.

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


### Native call manager teardown

The FFI call manager drains native workers and any `ffi.wait()` / result-query
operations that already acquired a call reference before releasing its call
records. The embedding must stop new FFI API entry and exclude concurrent
`ffi.start()` / `ffi.close()` while destroying the manager. Runtime-owned FFI
calls also retain their generic runtime activity leases until the native
function returns; shutdown does not interrupt arbitrary C functions.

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

The initial callback design is intentionally limited to callbacks made by a
native function executing synchronously on the VM-owning thread. A synchronous
`ffi.call(symbol, signature, args)` entry point is a prerequisite; it is not
currently part of the public API. The existing `ffi.start()` runs native code
on a worker thread, so callbacks originating from that worker will be rejected
in the initial design rather than blocking on an unavailable VM pump.

The planned registration form is:

```flat
callback = ffi.callback("s32(s32, s32)", #onCalculate)

#onCalculate
  c = math.calc('a + b')
  ffi.setReturn(c)
  log.write("Callback continues running")
  d = math.calc('c * 2')
  ffi.setReturn(d)
```

`ffi.setReturn(value)` sets or replaces the pending callback result; it does not
terminate the handler. The last value set is converted using the callback's C
return type when the handler completes. If the handler completes without
calling `ffi.setReturn()`, the callback returns the type's zero value (integer
or boolean `0`, floating-point `0.0`, pointer-like `NULL`; `void` has no
result). Calling `ffi.setReturn()` outside a synchronous FFI callback handler
is invalid.

Struct-by-value support, recursive callback entry, and callbacks from
`ffi.start()` workers are outside the initial scope. `ffi.callbackWithTask()` is implemented separately in FFI16-v30 and uses the
existing task event/subscriber machinery.


## Asynchronous callbacks (FFI16-v30)

`ffi.callbackWithTask(signature)` creates a `void` C callback. The signature
must therefore have a `void` result, for example `void(s32, f64)`. The returned
callback handle is also the numeric event source ID used with `task.spawnFor`:

```flat
callback = ffi.callbackWithTask(sig)
callbackPtr = ffi.callbackCode(callback)
sub = task.spawnFor(callback, 'ffi', 'callback', #onCallback)
```

Pass `callbackPtr` to C as a `ptr` argument. When C invokes it, the trampoline
copies the callback arguments into a FlatValue list and publishes that list
through the existing runtime event broker. The broker deep-copies the payload;
the native producer does not access VM variables, bytecode, or scheduler-owned
pools. `task.spawnFor` dispatches the handler on the VM scheduler, with the
argument list as its first parameter, followed by any bound arguments.

## Callback lifecycle hardening (FFI16-v31)

`ffi.callbackCode(callback)` returns the native function pointer encoded as an
unsigned integer suitable for a `ptr` argument. For a producer that may still
be calling the pointer while it is being shut down, use the two-phase lifecycle:

```flat
ffi.retireCallback(callback)
ffi.closeCallback(callback)
```

Between these calls, unregister the callback with the C library, stop its
producer, and join it. Registering a callback against an owner runtime also
holds an external-activity lease, independently of any `ffi.start()` worker. This keeps the runtime alive
when native code retains the callback pointer and invokes it after the original
call returns. Retirement cancels matching `ffi` subscriptions, prevents new
dispatches, waits for dispatches already admitted, and releases that activity
lease. The executable trampoline remains allocated and becomes a safe no-op,
so the native producer may continue calling the pointer while it is being
stopped. `ffi.callbackCode(callback)` remains valid between retirement and
final close. Only call `ffi.closeCallback` after
the C library can no longer start or continue calls through the pointer; close
then destroys the closure. Direct `ffi.closeCallback` remains supported when
the producer has already been stopped and joined. Using a pointer after final
close is invalid. The callback is fire-and-forget and always returns `void`;
synchronous result-producing callbacks remain a separate API concern.

Callback argument mapping: integer and floating-point scalar types become FlatL
numbers, `bool` becomes a boolean, `ptr` becomes an unsigned pointer-sized
number, `cstr` is copied into a FlatL string (maximum 1 MiB), and `str` remains
an opaque pointer number because callback ABI signatures do not carry a length.
The producer never waits for a subscriber. If a subscriber queue rejects an
event (for example due to `overflow: 'error'` or `'wait'`), that event is not
delivered; `dropOldest` or `dropNewest` are appropriate for fire-and-forget
sources.
