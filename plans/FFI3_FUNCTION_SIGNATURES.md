# FFI3 — Function Signatures

## Goal

Define and validate explicit C function signatures before any native invocation is allowed. FFI3 provides a small parser and immutable type descriptors; it does not call native code or marshal FlatL values.

## Signature grammar

A signature is written as `result-type(argument-type, ...)`, for example:

```text
b(str, str, s32, s32)
s32(s32, s32)
f64(f64, f64)
void(ptr, s64)
ptr()
void()
```

Whitespace around tokens is ignored. Supported types are:

- `void` — result only; no argument may have type `void`.
- `b` — FlatL boolean, represented at the C ABI boundary as a one-byte boolean value (0 or 1).
- `s16`, `s32`, `s64` — signed integers of exactly 16, 32 and 64 bits.
- `u16`, `u32`, `u64` — unsigned integers of exactly 16, 32 and 64 bits.
- `sX` — signed integer with the native pointer-sized integer width (`intptr_t`).
- `uX` — unsigned integer with the native pointer-sized integer width (`uintptr_t`); zero is valid.
- `f32`, `f64` — 32-bit and 64-bit floating-point values.
- `ptr` — opaque pointer value.
- `str` — one ABI pointer argument to FlatL string bytes. FFI does not append NUL and does not add an implicit length argument. Any length must be supplied explicitly as a separate argument in the signature and call argument list. Embedded NUL bytes are permitted by this contract.
- `cstr` — one ABI pointer argument to a NUL-terminated C string. FFI guarantees a terminator for the duration of the call, using temporary terminated storage when necessary.

The ABI is the platform's default C ABI. Variadic functions, structs/unions, callbacks, arrays, long double, platform-specific calling conventions and automatic C header parsing are not supported by this stage.

## C API

`include/flat_ffi_signature.h` exposes `FlatFfiType`, an opaque `FlatFfiSignature`, parsing/destruction, result and argument accessors, and type name/size helpers. Parsing is strict: unknown types, malformed delimiters, trailing text, `void` arguments and trailing commas are rejected. On failure, `*out` remains NULL.

## Conversion and ownership contract

- Integer types are fixed-width except `sX`/`uX`, whose width is native pointer width. Callers must range-check before conversion; FFI does not silently truncate or reinterpret values.
- `b` is normalized to 0 or 1 at the C ABI boundary.
- `f32` and `f64` use the corresponding C floating types; conversion and range checks belong to the invocation adapter.
- `ptr` is opaque and borrowed. FFI never frees it and does not infer pointee type or lifetime.
- `str` and `cstr` each occupy exactly one ABI argument. Neither causes an implicit length argument to be added. Their different byte-termination guarantees are described above.
- Pointer and string results are borrowed from the native function/library or another external owner. FFI does not copy or free pointed-to storage. Their validity is external unless a later explicit ownership API is added.
- A signature descriptor owns only its parsed type array. It does not own library, symbol, argument or result memory.

## Tests

`sh test/ffi/run_signature.sh` and `make test-ffi-signature` cover all supported type tokens, native-width sizes, whitespace, zero-argument/void-result signatures, descriptor access, invalid indices, obsolete/unknown tokens, void arguments, malformed commas and trailing text. The FFI1/FFI2 library and symbol lifetime tests remain separate and must continue to pass.

## Boundaries

- No `use ffi` module registration or FlatL-language wrapper yet.
- No native invocation, dynamic call frame, libffi dependency or argument marshalling yet.
- No implicit ownership transfer for pointers or strings.
- No change to `native`, Native Modules, Native Executor, task cancellation or worker shutdown.

## Checkpoint

The signature parser and standalone host tests validate this grammar. Project-owner Termux validation is required before treating the updated FFI3 contract as validated.

## FFI4 prerequisite: symbol pinning

The library manager additionally exposes `flat_ffi_symbol_pin()` and
`flat_ffi_symbol_unpin()`. Pin acquisition copies the symbol address and
increments the owning generation's active pin count while the manager lock
still protects the symbol entry. This closes the race where `symbol_close()`
can otherwise free the symbol entry and unload its library after an invocation
has copied only the raw function pointer. A call handle must hold this pin until
the worker has completely returned, including when the public symbol handle is
closed while the call is running.
