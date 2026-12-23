# FFI3 — Function Signatures

## Goal

Define and validate explicit C function signatures before any native invocation is allowed. FFI3 provides a small parser and immutable type descriptors; it does not call native code or marshal FlatL values.

## Signature grammar

A signature is written as `result-type(argument-type, ...)`, for example:

```text
 i32(i32, f64)
 void()
 ptr(cstr, u64)
```

Whitespace around tokens is ignored. The supported types are:

- `void` — result only; no argument may have type `void`.
- `bool`
- `i8`, `u8`, `i16`, `u16`, `i32`, `u32`, `i64`, `u64`
- `f32`, `f64`
- `ptr` — opaque pointer value.
- `cstr` — pointer to a NUL-terminated C string.

The ABI is the platform's default C ABI. Variadic functions, structs/unions, callbacks, arrays, long double, platform-specific calling conventions and automatic C header parsing are not supported by this stage.

## C API

`include/flat_ffi_signature.h` exposes `FlatFfiType`, an opaque `FlatFfiSignature`, parsing/destruction, result and argument accessors, and type name/size helpers. Parsing is strict: unknown types, malformed delimiters, trailing text, `void` arguments and trailing commas are rejected. On failure, `*out` remains NULL.

## Conversion and ownership contract

- Integer types are fixed-width values. Callers must range-check before conversion; FFI3 does not silently truncate or reinterpret values.
- `bool` is represented as a one-byte C boolean value at the descriptor boundary; the eventual invocation adapter must normalize FlatL truth values to 0 or 1.
- `f32` and `f64` are IEEE-style C floating values where supported by the host ABI; the adapter must reject non-finite/range conversions if the FlatL conversion contract requires it.
- `ptr` is opaque and borrowed. FFI never frees it and does not infer pointee type or lifetime.
- `cstr` is a borrowed pointer to NUL-terminated bytes. FFI never frees it. The caller must keep the bytes alive through the entire native call. Embedded NUL truncation is inherent to the C-string ABI.
- Pointer and C-string results are borrowed from the native function/library or another external owner. FFI does not copy or free the pointed-to storage. Their validity is external unless a later explicit ownership API is added.
- A signature descriptor owns only its parsed type array. It does not own library, symbol, argument or result memory.

## Tests

`sh test/ffi/run_signature.sh` and `make test-ffi-signature` cover supported types, whitespace, zero-argument/void-result signatures, descriptor access, invalid indices, unknown types, void arguments, malformed commas and trailing text. The FFI1/FFI2 library and symbol lifetime tests remain separate and must continue to pass.

## Boundaries

- No `use ffi` module registration or FlatL-language wrapper yet.
- No native invocation, dynamic call frame, libffi dependency or argument marshalling yet.
- No implicit ownership transfer for pointers or strings.
- No change to `native`, Native Modules, Native Executor, task cancellation or worker shutdown.

## Checkpoint

Host tests pass for the standalone signature parser. Termux validation is pending until run by the project owner.
