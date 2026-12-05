# Plan 164 — Dynamic Pool Memory Footprint Benchmark (Archive 661)

## Goal

Provide a repeatable staged workload for observing the dynamic STRING REF,
LIST and OBJECT pool allocations in the FLEditor Memory monitor. The workload
prints phase markers so the user can correlate the monitor timeline with each
allocation and release phase.

## Workload

`examples/memory_pool_footprint.fl` runs these phases in order:

1. `baseline` — no explicit STRING REF, LIST or OBJECT value has been created.
2. `string` — creates a non-inline string payload.
3. `list` — creates a LIST value.
4. `object` — creates an OBJECT value.
5. `released` — assigns `null` to all three variables.

The FLEditor copy is registered in `docs/fleditor_site/examples/manifest.json`
and described in the examples README.

## Interpretation and limitations

- The existing telemetry scope is `value_storage_only`; it measures tracked
  value-storage allocations, not the complete VM, WASM linear memory, browser
  heap, or process RSS.
- The staged workload is a reproducible observation fixture, not a standalone
  benchmark claiming a numeric before/after improvement.
- A true before/after comparison requires running the same fixture against the
  pre-change archive and this archive in the same Emscripten/browser setup.
- This environment has no `emcc`, so no actual WASM/browser measurement is
  claimed here.

## Validation

- `make -j2` — PASS.
- `bin/run_tests flvm[212] memory -v -e` — 21/21 PASS.
- `bin/run_tests --categ=bench -v -e` — timed out during case 12 after cases
  1–11 passed; no claim that the full benchmark category passed.
- `bin/flc` + `bin/flvm` compile/run of the staged example — PASS; all five
  phase markers printed.
