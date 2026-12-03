# 148 — Sync Phase I cross-primitive lifecycle audit

## Status

Implemented in Archive 550 as Step 7 of
[Plan 141](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md). Step numbering is
independent from archive numbering.

## Scope

Audit the Phase I primitives together:

- Mutex (`mx`)
- Named Locks (`nl`)
- Resource Locks (`rl`)
- WaitGroup (`wg`)
- Once (`oc`)
- Atomic (`at`)

This is an integration and lifecycle checkpoint, not a new public primitive.

## Audit findings and changes

### Runtime ownership and handle identity

- Numeric handles for `mx`, `rl`, `wg`, `oc` and `at` are allocated from the
  same runtime-local monotonic sequence. Named Locks remain string-addressed.
- Added `sync#007` to verify that simultaneously live handles from all five
  numeric registries are positive and pairwise distinct.
- Handles are scoped to one runtime; they are not pointers or process-global
  identifiers.

### Runtime teardown

- `WaitGroup` entries were already reclaimed by `flat_runtime_destroy()`.
- `Once` and `Atomic` entries were previously reclaimed by
  `flat_runtime_run_scheduled()` before it called `flat_runtime_destroy()`.
  That made cleanup depend on one host execution helper and left the direct
  `FlatRuntime` destroy path inconsistent with the documented runtime-owned
  lifecycle.
- Moved final `Once` and `Atomic` registry reclamation into
  `flat_runtime_destroy()`. The scheduled-run helper now relies on the same
  canonical teardown path.
- `sync#007` intentionally leaves an unclosed WaitGroup, Once and Atomic
  handles and destroys the runtime through the direct host API. It runs in
  cooperative and native worker-pool modes.
- Mutex and Resource Lock retain their explicit close/reference requirements.
  Named Lock entries are reclaimed when the owner and waiter queue become
  empty.

### Cross-primitive integration

`sync#007` composes Mutex, Resource Lock and Named Lock use with task
registration in a WaitGroup, a shared Once initializer and an Atomic counter.
It verifies the terminal WaitGroup summary, exactly-once initialization,
shared atomic increments and handle-ID uniqueness.

Existing focused cases remain responsible for their specialized invariants:
FIFO/non-barging handoff, poison/recovery, multi-key Resource Lock fairness,
wait-graph cycle detection, waiter cancellation, owner terminal cleanup,
Once continuation/failure retry, Atomic checked overflow and worker
linearizability. The new case does not replace those cases.

### Channel boundary

Channel transactions remain a distinct snapshot/commit/revert facility.
Public Sync locks coordinate task execution but do not make VM-local variables
shared and do not replace Channel transactions. Shared mutable application
data in the integration test is stored in a Channel.

### Native module admission

All Phase I native names are registered in the static native signature table
under the required `sync` module identifier. The module is not treated as an
optional third-party plugin; its native IDs and bridge callbacks are part of
the core runtime build. `sync#007` compiles and executes the mixed surface.

## Validation

- `make -j2` — PASS.
- `bin/run_tests 'sync[7]' -v -e` — PASS (1/1), both cooperative and worker
  pool paths.
- `make fleditor-examples-smoke` — PASS.
- `make docs` — PASS.
- Full `sync` and FLVM suites intentionally not run; the user runs them
  periodically.
- ASan/UBSan, TSan and actual Emscripten/WASM linking remain Step 8 work.

## Files

- Runtime teardown ownership: `src/common/flat_runtime.c`.
- Focused integration test: `test/cases/sync/007_lifecycle/`.
- Source and FLEditor example: `examples/task_channel/sync_lifecycle.fl` and
  `docs/fleditor_site/examples/task_channel/sync_lifecycle.fl`.
- Native API and validation notes: `doc_src/natives/sync.md`.
