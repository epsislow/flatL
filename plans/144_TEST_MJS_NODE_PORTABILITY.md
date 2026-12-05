# Plan 144 — test-mjs Node portability

## Problem

On Termux/Android, the Linux-only `NODE` selector used by the FLEditor server can be empty. A standalone `.mjs` smoke target that invokes `$(NODE)` then expands to the script path alone; `/bin/sh` tries to execute JavaScript as a shell script and reports `import: not found`.

## Decision

- Keep `NODE` dedicated to the Linux FLEditor server environment and its WSL safeguards.
- Introduce `FLEDITOR_TEST_NODE ?= node` for standalone FLEditor smoke/regression scripts.
- Use that variable consistently in standalone smoke targets, including Monitoring Settings and Task Lifecycle Diagnostics.
- Keep `WASM_NODE` separate for WASM headless tests.
- Document the override for environments where the Node executable is not named `node`.

## Verification

- `make fleditor-monitoring-settings-smoke`
- `make fleditor-task-lifecycle-diagnostics-smoke`
- `make -n test-mjs` to inspect command expansion

The full `test-mjs` target also includes WASM/E2E prerequisites and should be run on a host with the required Emscripten toolchain.
