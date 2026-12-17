# Stage1047 – DBLM GET callback without internal timing

## Goal

Run a controlled experiment to determine whether the internal profiling timestamps materially inflate the measured FLJ1 `dblm.get()` callback duration.

## Changes

- Remove all `FLAT_DBLM_GET_PROFILE` timestamp reads and profile output from `dblm_get_view_to_json()`.
- Remove the callback-local serializer-detail profiling branch from this callback; it now always calls the ordinary `flat_dblm_bjson_stringify_view()` entry point.
- Remove the separate `result_install_ns` timing around installation of the callback result.
- Keep the callback's functional operations and their order unchanged: FLJ1 fast-open, root view, output allocation, direct serialization, document close, `strlen`, inline/pool result construction.
- Keep runtime-layer profiling in `flat_dblm_get_view()`, including `callback_control_ns` and `callback_ns`. This allows the callback to be measured externally while it contains no internal timing calls.
- No serializer implementation changes, no cache changes, no public API changes, and no LMDB transaction/durability changes.

## Experiment

Run the existing `test/bench/dblm_json_set_get_compare.sh` with `FLAT_DBLM_GET_PROFILE=1`. The expected profile output for format 1 is runtime-only. Compare `callback_ns` against Stage1046 under the same rows, updates, rounds, warmups, map size, device, and build settings.

Use three measured rounds. Correctness must remain PASS for both JSON formats. The profile-enabled run is diagnostic only; compare ordinary benchmark timings with profiling disabled if assessing end-user performance.

## Interpretation

- If `callback_ns` falls materially, the previous internal timing/instrumentation was contributing measurable overhead.
- If it remains near the Stage1046 value, the unexplained callback time is real work outside the individually measured phases, or instrumentation overhead is negligible. The next experiment should isolate callback sections without adding timestamps inside the callback, using external control callbacks or separate builds.

## Scope and compatibility

This is a diagnostic stage, not a performance optimization. `dblm.get()` semantics, FLJ1 bytes, JSON output, result ownership, `jsonFormat:0`, `jsonFormat:1`, LMDB durability, autocommit, and transaction behavior remain unchanged.
