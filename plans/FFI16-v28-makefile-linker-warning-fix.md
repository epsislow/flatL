# FFI16-v28 — Makefile linker-warning fix

## Problem

On POSIX builds, the Makefile appends `-lutil` to `LDFLAGS`. The shared FLVM test-object compilation rules also passed `LDFLAGS` to compiler invocations using `-c`. Clang/GCC therefore emitted `-Wunused-command-line-argument` warnings because a link-only library option was present during compilation.

## Change

Removed `LDFLAGS` from the five FLVM test-object compilation recipes, including the three runtime testing variants and TLS listener testing variant. `LDFLAGS` remains on executable/shared-library link commands, so `-lutil` continues to be linked where required.

No warning suppression flags were added. No runtime, ABI, or feature behavior changed.

## Validation

- Source inspection confirms the five `-c` object recipes no longer pass `LDFLAGS`.
- Link recipes retain `LDFLAGS`.
- Patch applies cleanly to the FFI16-v27 baseline.
- ZIP integrity check passes.
- Full Termux build/test validation remains to be run by the project maintainer.
