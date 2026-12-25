# FFI16-v14 — Skip VM tests when FFI is not built

## Goal

Use the test-runner optional-module mechanism for every VM-level FFI case.
The FFI suite must be skipped when the current `flvm --mods` does not report
`ffi`, and must execute normally when the module is present.

## Implementation

- Added `mods = "ffi"` to every `test/cases/mod_ffi/*/case.toml`.
- Reused the existing `mods=` behavior in `src/run_tests/main.c`; no new skip
  mechanism or special-case FFI logic was added to the runner.
- The runner reports `skip (missing mod ffi)` in per-case output and increments
  the skipped count, rather than counting these cases as failures.
- Other suites and cases are unaffected.

## Validation

The source-level metadata audit confirms all 12 FFI VM cases declare the
required module. Termux validation should cover both configurations:

- Build without FFI, run `bin/run_tests mod_ffi -e`, and verify 12 skipped.
- Build with `ffi=1`, run `make ffi=1 test-ffi-vm`, and verify all 12 pass.

The second configuration was already validated on the v13 baseline; the new
skip behavior still requires the user's no-FFI build validation.
