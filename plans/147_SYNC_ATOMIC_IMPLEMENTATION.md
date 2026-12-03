# 147 — Sync Atomic (`at`) implementation

## Status

Implemented in Archive 549 as the sixth implementation step in Plan 141.
Archive numbers identify source snapshots; the step number is independent of
archive numbering.

## Public API

```text
sync.atCreate(initialValue) -> atomicId
sync.atLoad(atomicId) -> s64
sync.atStore(atomicId, value) -> BOOL
sync.atAdd(atomicId, delta) -> s64
sync.atExchange(atomicId, value) -> s64
sync.atCompareExchange(atomicId, expected, desired) -> BOOL
sync.atClose(atomicId) -> BOOL
```

## Value contract

- One immutable numeric domain: signed 64-bit whole integers.
- Accepted input values are whole numeric values in `INT64_MIN..INT64_MAX`.
  FlatL untyped numeric literals are `f64`, so callers must use explicit
  integer suffixes (for example `0:s64`, `1:s64`). Typed `s8`/`s16`/`s32`,
  `s64`, and unsigned integer values up to `INT64_MAX` are accepted.
- Decimal/floating values, BOOL, strings, collections and unsigned values
  above `INT64_MAX` are rejected.
- `atLoad` returns the current value; `atStore` returns true; `atAdd` returns
  the new value; `atExchange` returns the previous value.
- `atCompareExchange` is strong: it compares exactly with `expected`, stores
  `desired` only on equality, and returns whether the exchange occurred.
- `atAdd` checks signed overflow. Overflow raises `sync.atAdd.overflow` and
  leaves the stored value unchanged. Arithmetic never wraps or saturates.

## Concurrency and lifecycle

- Atomic handles are opaque runtime-local numeric IDs, allocated from the
  runtime's existing unique sync-handle sequence.
- Handles are transferable between tasks. There is no task ownership, waiter
  queue, poisoning or task-terminal cleanup requirement.
- All operations validate the calling task and handle while holding the
  runtime scheduler mutex. That mutex is the linearization point and provides
  one sequentially consistent total order across all Atomic operations.
- Operations are short and synchronous. They do not suspend a FlatL task or
  wait for another task. The scheduler mutex is released before returning to
  VM execution.
- `atClose` removes the handle. As with other explicit resource closes, the
  caller must ensure no other task will subsequently use that ID. A stale or
  unknown ID raises `sync.at.handle.invalid`.
- Runtime teardown frees all remaining Atomic values.

## Implementation map

- `include/flat_task_native.h`: native bridge callbacks.
- `include/flat_native.h`: public native IDs.
- `include/flat_native_mod.h`: native declarations.
- `src/lib/native_registry.c`: public names/signatures and required-native
  classification.
- `src/lib/native_dispatch.c`: native dispatch.
- `src/lib/mod_sync.c`: typed integer parsing, argument validation and public
  return values.
- `src/common/flat_runtime.c`: runtime-owned registry and serialized
  operations.
- `test/cases/sync/006_atomic/`: focused FlatL and runtime C integration
  coverage.

## Tests

`sync#006` compiles the source example and focused programs, then verifies:

- exact `s64` load/store/add/exchange/compare-exchange behavior;
- successful and unsuccessful strong compare-exchange;
- four concurrent tasks incrementing one atomic value to exactly 1000;
- cooperative scheduler and native worker-pool behavior;
- checked positive overflow with no wraparound;
- rejection of untyped decimal input.

Run only this stage's test with:

```bash
bin/run_tests 'sync[6]' -v -e
```

The full `sync` and `flvm` suites are intentionally not run as part of this
checkpoint; the user runs the complete suites periodically.

## Validation recorded for Archive 549

- `make -j2`: PASS.
- `sync[6]`: PASS (1/1), including cooperative and worker-pool execution.
- `make docs`: PASS (84 sections).
- Full `sync` and FLVM suites: not run by design.

## Follow-up

Step 7 in Plan 141 is the cross-primitive lifecycle audit for `mx`, `nl`,
`rl`, `wg`, `oc` and `at`. Step 8 covers stress, sanitizer and portability
validation. Phase II `rw` and `br` remain deferred.
