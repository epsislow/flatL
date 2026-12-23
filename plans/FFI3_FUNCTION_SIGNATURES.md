# FFI3 — Function Signatures

## Goal

Define and validate explicit C function signatures before native invocation. FFI3 provides immutable parsed type descriptors; FFI4 consumes these descriptors to marshal arguments and invoke functions.

## Signature grammar

A signature is written as `result-type(argument-type, ...)`, for example:

```text
s32(s32, f64)
void()
ptr(cstr, u64)
bool(str, str, s32, s32)
```

Whitespace around tokens is ignored. Signature names follow FlatL numeric subtype conventions, not C-style `i32`/`i64` aliases.

Supported type vocabulary for the FFI design:

- `void` — result only; no argument may have type `void`.
- `bool`
- `s16`, `s32`, `s64`, `sX`
- `u16`, `u32`, `u64`, `uX`
- `f32`, `f64`
- `ptr` — one opaque pointer argument/result.
- `str` — one pointer ABI argument to FlatL string bytes; no hidden length argument and no NUL appended by FFI.
- `cstr` — one pointer ABI argument to NUL-terminated C-string bytes.

The exact ABI mapping for `sX` and `uX` must be confirmed against FlatL's numeric subtype definitions before invocation is implemented. Do not assume C `long` or `size_t` without verifying target semantics. If `s8`/`u8` support is desired, add it as an explicit reviewed extension rather than silently accepting C-style aliases.

The ABI is the platform's default C ABI. Variadic functions, structs/unions, callbacks, arrays, long double, platform-specific calling conventions and automatic C header parsing are not supported by the current design.

## String and pointer semantics

- `ptr` is opaque and borrowed. It conveys no pointee type, size, ownership, mutability or lifetime. FFI never frees it.
- `str` is exactly one ABI pointer. It does not expand into pointer-plus-length and does not add a hidden parameter. The pointer addresses the logical FlatL string bytes. A terminating NUL in FlatL's internal storage is not part of the logical payload and must not be counted or exposed as payload. If the C function needs a length, the caller declares and supplies that length as a separate explicit argument in the signature.
- `cstr` is exactly one ABI pointer to NUL-terminated bytes. FFI guarantees a terminating NUL for the duration of the call, using temporary call-owned storage if needed. Embedded NUL follows ordinary C-string truncation semantics.
- `str` may carry embedded NUL bytes because it is not length-delimited at the ABI level by FFI but the C function may receive the length separately as another declared parameter. `cstr` is for conventional NUL-terminated C APIs.
- `ptr`, `str` and `cstr` results are borrowed by default. FFI does not copy or free returned storage or infer an allocator/deallocator.

## Numeric conversion contract

- Integer values must be range-checked before conversion to the declared ABI width. No silent truncation, sign reinterpretation or overflow.
- `bool` is normalized to the C ABI boolean representation agreed by the invocation adapter (0 or 1).
- `f32` and `f64` map to the corresponding C floating ABI types where supported.
- `sX` and `uX` target-width semantics remain an explicit pre-FFI4 confirmation item.

## C API

`include/flat_ffi_signature.h` exposes `FlatFfiType`, an opaque `FlatFfiSignature`, parsing/destruction, result and argument accessors, and type name/size helpers. The C descriptor may be an opaque allocated structure internally. This does not imply that FlatL exposes signature descriptors as object values: FlatL-facing signature values are numeric opaque Signature Handle IDs.

Parsing is strict: unknown types, malformed delimiters, trailing text, `void` arguments and trailing commas are rejected. On failure, `*out` remains NULL.

## Boundaries

- No automatic C header parsing or signature inference.
- No native invocation or argument marshalling in FFI3 itself.
- No implicit ownership transfer for pointers or strings.
- No change to `native`, Native Modules, Native Executor, task cancellation or worker shutdown.

## Checkpoint

The current parser implementation predates the final FlatL type vocabulary and must be updated as part of the FFI4 implementation work. The plan above is the design target; it is not a claim that the current parser already accepts every listed type.
