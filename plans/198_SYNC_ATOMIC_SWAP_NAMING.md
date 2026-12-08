# Archive 758 — Sync Atomic Swap API naming

## Goal

Use a concise, paired naming scheme for the two atomic replacement
operations without changing their runtime semantics.

## Public API

- `sync.atSwap(atomicId, value) -> s64`: unconditionally stores `value` and
  returns the previous value.
- `sync.atSwapIf(atomicId, expected, desired) -> BOOL`: atomically compares
  the current value with `expected`; if equal, stores `desired` and returns
  `true`. Otherwise it leaves the value unchanged and returns `false`.
- `sync.atExchange` and `sync.atCompareExchange` are no longer registered
  public native names. The replacement names are `atSwap` and `atSwapIf`.

All operations retain the existing signed 64-bit integer domain, sequentially
consistent ordering, runtime-local transferable handles, and no-suspension
behavior. `atSwapIf` remains a strong compare-and-swap operation with no
spurious failure.

## Implementation

- Renamed native registry entries, native IDs, dispatch targets, native
  handlers, and TaskNativeBridge callbacks to `atSwap` / `atSwapIf`.
- Updated argument-diagnostic identifiers to `sync.atSwap.args` and
  `sync.atSwapIf.args` (and their allocation diagnostics).
- Updated the normative `sync` API index and atomic reference section.
- Updated `sync#006` to verify the previous-value result from `atSwap`, both
  success and mismatch results from `atSwapIf`, and the final stored value in
  cooperative and native-worker execution.

## Regression coverage

`test/cases/sync/006_atomic/` continues to cover load/store/add, four-worker
linearizable increments, checked overflow, and integer-domain validation, and
now explicitly asserts:

- `atSwap` returns the old value;
- `atSwapIf` returns `true` and stores the desired value on a match;
- `atSwapIf` returns `false` and leaves the value unchanged on a mismatch.

## Validation

Run the focused `sync[6]` case through `bin/run_tests`; the full test suite is
not part of this stage.
