# FFI13 — Opaque C Struct Pointer Interoperability

## Scope

FFI13 validates interoperability with C structures through opaque pointers.
A C library owns allocation, layout, field access, and destruction. FlatL only
receives and passes the address using the existing `ptr` ABI type.

This deliberately does **not** add by-value C aggregate arguments/results,
structure descriptors, unions, bitfields, or automatic memory ownership to the
FFI API. Those require a separate ABI type/layout design.

## VM coverage

`mod_ffi#7` performs the following lifecycle:

1. Call a C factory with `ptr(s32, f64, cstr)` and receive an opaque pointer.
2. Pass the pointer to independent C accessors using `s32(ptr)`, `f64(ptr)`,
   and `u32(ptr)` signatures.
3. Verify the record's code, weight, and label length.
4. Release the allocation through `void(ptr)`.
5. Close every call, signature, symbol, and finally the library.

The fixture's structure definition and field offsets remain private to C. This
is the intended pattern for libraries that expose opaque handles rather than
public by-value aggregates.

## Ownership contract

- The C factory owns the allocation and returns a borrowed opaque address to
  FlatL; FlatL must not dereference or free it itself.
- The C destroy function is the sole owner-side release operation.
- The pointer must not be used after the destroy call completes.
- FFI's existing call-owned argument copying and symbol/library pinning remain
  unchanged.

## Validation

Run `make ffi=1 test-ffi-vm`. The VM suite contains eight passing cases after the FFI14 directory-ID collision fix.
The platform-specific shared-library fixture continues to be selected by the
`FLAT_FFI_TEST_LIBRARY` environment variable.
