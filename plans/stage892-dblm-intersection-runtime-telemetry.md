# Stage892 — DBLM Intersection Runtime Telemetry

## Goal

Provide opt-in diagnostics for the adaptive multi-index JSON_QUERY intersection planner, without adding a public FlatL API, persistent metadata, or default runtime overhead.

## Implementation

- Added `dblm_trace=1` build option to Native and WASM build configuration. The default is `0`; telemetry code is compiled out unless explicitly enabled. A diagnostic build remains quiet unless `FLAT_DBLM_TRACE=1` is set at runtime.
- When runtime environment variable `FLAT_DBLM_TRACE=1` is set, emit one `DBLM-INTERSECTION` line per multi-index query with selected index count, initial/final candidates, number of passes, inline/sparse/heap-bitmap strategy counts, peak estimated temporary candidate storage, and fallback status.
- Peak storage accounts for candidate descriptor capacity, packed key arena capacity, and current membership allocation (bitmap or sparse position vector). It is an internal estimate, not process RSS.
- Added `test/bench/dblm_intersection_telemetry.sh`, which validates telemetry against the 2/4/8-index matrix and requires observed sparse and bitmap passes.
- Documented enablement, output fields, and validation procedure in `doc_src/natives/dblm.md` and `test/bench/README.md`.

## Compatibility

- No public DBLM API, index format, query semantics, or normal-build output changes.
- Same instrumentation is available in Native and WASM diagnostic builds; WASM diagnostics use the Emscripten standard-error stream.
- Default builds compile telemetry out.
