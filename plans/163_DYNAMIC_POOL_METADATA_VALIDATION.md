# Plan 163 — Dynamic Pool Metadata: Failure and Sanitizer Validation

## Scope

Validate the dynamic metadata allocation introduced for `FlatStringPool` and
`FlatCollectionPool`. Keep the public slot limits and numeric IDs unchanged.

## Findings and corrections

- Updated `flvm#212` telemetry expectations: the first slot allocation now
  creates retained metadata, so releasing a STRING REF releases its payload
  while keeping the slot/free-list capacity available for reuse.
- Corrected allocator telemetry accounting for the first dynamic allocation:
  a zero-capacity-to-nonzero transition is recorded as a new allocation rather
  than a resize. Subsequent capacity growth remains a resize.
- `flat_coll_set_allocator_stats()` now skips zero-byte list/object metadata
  allocations when a stats object is attached before either pool has grown.
  This prevents two phantom active-allocation counts and keeps allocation/free
  counters balanced.
- Added deterministic allocation-failure coverage to `flvm#212` using
  link-time `malloc`/`calloc` wrappers scoped to the test harness. It exercises
  String Pool slot-table and free-list allocation failures, every allocation
  in the LIST metadata reserve, every allocation in the OBJECT metadata reserve,
  and body-allocation failures after metadata reservation. Each path verifies
  recovery and complete cleanup.

## Validation

- `make -j2` — PASS.
- `make docs` — PASS (85 sections).
- `bin/run_tests list obj memory values[10] flvm[212] -v -e` — PASS (44/44).
- AddressSanitizer + UndefinedBehaviorSanitizer build of the focused memory
  telemetry/failure-injection harness — 10/10 consecutive runs PASS with
  LeakSanitizer enabled.
- `make test-emscripten-no-pthreads TEST_BIN=/tmp/flatl-emscripten-branch-660`
  and the resulting branch-contract harness — PASS. This uses the host compiler
  to exercise the `__EMSCRIPTEN__` single-thread branch; it is not a WASM link.
- Actual `emcc` build and FLEditor browser/WASM smoke remain unverified because
  `emcc` is unavailable in this environment.
- No full test suite was run.

## Memory telemetry semantics

String Pool bytes include dynamically allocated slot/free-list metadata and
STRING REF payloads. Collection Pool bytes include dynamically allocated
slot/free-list/shape metadata, collection bodies and LIST/OBJECT backing arrays.
Metadata remains allocated for reuse until pool destruction; current bytes
return to zero after runtime teardown, while peak/cumulative counters retain
short-lived growth.
