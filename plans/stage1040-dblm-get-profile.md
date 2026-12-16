# Stage1040 – DBLM FLJ1 get profiling

## Goal

Measure the ordinary `dblm.get()` path for `jsonFormat:1` before making further performance changes. Stage1039 removed the intermediate FLJ1 copy and adopted the final JSON buffer, but end-to-end timings remained close to Stage1038. This stage adds opt-in diagnostic timing only; it does not change the default runtime behavior or public API.

## Instrumentation

Enable with `FLAT_DBLM_GET_PROFILE=1` when running `test/bench/dblm_json_set_get_compare.sh`.

- Runtime: handle/transaction resolution and key validation, read transaction begin, `mdb_get`, and callback duration.
- Native callback: FLJ1 view open/validation, JSON output allocation, direct serialization, and final string adoption/inline conversion.
- The benchmark collects per-call diagnostic records and prints aggregate count, total, average, minimum, and maximum microseconds for each phase. Profile records are removed from stderr before the benchmark checks for actual runtime errors.

## Constraints

- Profiling is disabled by default.
- No changes to `dblm.set()`, durability, autocommit, indexes, or JSON format semantics.
- No public API changes.
- Diagnostic timings are not clean performance benchmark timings; rerun without the profile environment variable for performance comparisons.

## Validation

- Build and run the existing ordinary JSON set/get benchmark with profiling disabled.
- Run a small profiled benchmark and verify both correctness and phase summaries.
