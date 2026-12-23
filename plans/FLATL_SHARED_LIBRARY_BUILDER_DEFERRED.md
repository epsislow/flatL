# Deferred Plan — FlatL Shared Library Builder (`.so` / `.dll`)

**Status:** Deferred; explicitly out of scope for the current FFI1–FFI5 work.

## Goal

Allow a FlatL program to be packaged as a native shared library that other
programs can load through a conventional platform ABI: ELF `.so` on supported
Unix-like systems and PE/COFF `.dll` on supported Windows toolchains.
Consuming programs call explicitly exported FlatL functions through a
C-compatible ABI without depending on FlatL's internal VM representation.

## Initial implementation direction

Start with a shared library that embeds the FlatL runtime and compiled FlatL
program/bytecode, plus generated C ABI wrappers for explicitly exported
functions. The library should expose an explicit lifecycle API, initially
along the lines of:

```c
FlatLibrary *flat_library_open(void);
void flat_library_close(FlatLibrary *library);
```

The exact ABI, error model, symbol naming, runtime linkage, and multi-instance
behavior must be designed when this work is scheduled. Multiple independent
FlatL instances should be considered from the start.

An eventual FlatL declaration might look like:

```flat
export fn add(a: s32, b: s32) -> s32 {
    return a + b
}
```

This syntax is illustrative, not an accepted language specification. The
compiler/build tool could generate the public C header and wrapper symbols.

## Alternatives and complementary mechanisms

- Native AOT compilation could eventually generate machine code for exported
  functions and link it into a shared library. This requires a native code
  generation backend and is not a prerequisite for the initial runtime-
  embedding approach.
- `libffi` closures (`ffi_closure`) may support dynamic callbacks and
  runtime-generated entry points, but do not replace the linker or provide a
  complete shared-library packaging solution.

## Design topics to resolve when resumed

- Export declarations, supported ABI types, symbol visibility and naming.
- Generated public C headers and wrapper implementation.
- Runtime initialization, explicit open/close, multiple instances and
  thread-safety/reentrancy rules.
- Error and panic propagation across the C ABI boundary.
- Argument/result ownership, strings, pointers and callbacks.
- ELF and PE/COFF build integration, including Windows exports.
- Runtime and dependency packaging/version compatibility.
- Tests loading the generated library from independent C and C++ programs.

## Scope boundary

This is a future compiler/build/runtime feature. It is not part of FFI4 Call
Handles, does not delay FFI4, and must not be pulled into current FFI work
unless explicitly rescheduled.
