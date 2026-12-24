# FFI12 — ABI Layout and Numeric Boundaries

## Scope

FFI12 validates fixed-width integer argument/result round-trips and native-width
integer boundaries through the VM. It also rejects values that cannot be
represented by `intptr_t` or `uintptr_t` before narrowing them.

## Numeric conversion rules

- `s16`, `s32`, `s64`, `u16`, `u32`, and `u64` preserve their declared C widths.
- `sX` accepts only values in `[INTPTR_MIN, INTPTR_MAX]`.
- `uX` accepts only values in `[0, UINTPTR_MAX]`.
- No modulo truncation is performed when converting a FlatL integer to a
  narrower native-width argument.
- Returned integer values are widened to FlatL's exact signed/unsigned 64-bit
  whole-number representation.

## Tests

`mod_ffi#7` round-trips fixed-width boundary values and obtains the native
`intptr_t` minimum / `uintptr_t` maximum from C before passing them back through
`sX` / `uX`. The C predicates verify that the values arrive unchanged on both
32-bit and 64-bit targets.

## Non-goals

This stage does not add struct-by-value support, aggregate layout descriptions,
callbacks, or new public FFI API functions. Platform execution still needs to be
validated on the corresponding toolchains.
