# UIB1-v4 — Minimal public session API

## Changes

- Exposed `uibash.createTerm()`, `uibash.termExists(termId)` and
  `uibash.destroyTerm(termId)` through the optional native module.
- The API operates only on the `FlatUibashCore` owned by the current
  `FlatRuntime`; it does not use a process-global registry.
- `createTerm()` returns a numeric ID. `termExists()` returns BOOL.
  `destroyTerm()` returns true for a successful removal and false for an
  unknown/already destroyed numeric ID. Invalid argument types/values and
  calls without a runtime context produce native errors.
- Operations are protected by the owning runtime scheduler lock to serialize
  access from concurrent runtime tasks.
- Added a FlatL pipeline test covering the public API, monotonic ID behavior, and concurrent task calls in cooperative and four-worker runtime modes.
- No terminal I/O, terminal mode management, key decoding, rendering, redraw
  scheduling, or widget APIs were added.

## Validation

- `make flc -j2 uibash=1`: passed.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: passed.
- `make run_tests -j2 uibash=1`: passed.
- `bin/run_tests uibash`: 5 passed, 0 failed.
- `bin/run_tests uibash -v -e`: 5 passed, 0 failed; no per-test success output.
- The public API pipeline passed in cooperative mode and with four runtime workers.
- Disabled build: `make BINDIR=/tmp/uibash-v4-off-bin flc flvm -j2 uibash=0 ...`: passed; `--mods` omits `uibash` and importing it is rejected.
- WASM Makefile dry-run confirms `uibash=1` includes both Core and native API sources, while `uibash=0` omits them. A full Emscripten build was not run.
- No changes were made to `bin/run_tests`; functional success output remains limited to the runner's normal progress markers and summary.
