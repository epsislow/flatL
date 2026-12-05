# Plan 143 — Telemetry Audit & Native Runtime Performance

## Audit findings
- Native VM allocator telemetry is already opt-in through
  `FlatVmOptions.memory_stats`; NULL is the default OFF path.
- String/collection pool instrumentation already checks for a NULL stats
  pointer, so native runs that do not request counters do not update allocator
  counters.
- `FlatMemLiveStats` is not optional diagnostics: it powers the language-level
  `mem.bool_used()`, `mem.num_used()`, `mem.str_used()` and `mem.null_used()`
  APIs. It must remain active to preserve FlatL semantics.
- The 500-entry task-history ring and runtime WASM telemetry APIs are compiled
  only under `FLAT_WASM_BUILD`; native runtime builds do not include that ring.
- FLEditor previously always attached allocator stats even with Monitoring
  disabled. This stage connects its Monitoring switch to allocator stats.

## Changes
- `FlatMemAllocatorStats.enabled` allows runtime ON/OFF without detaching the
  stats pointer; NULL still means OFF.
- `flat_mem_allocator_stats_reset()` enables a freshly reset stats object.
- `flat_mem_allocator_stats_set_enabled()` pauses/resumes collection.
- FLEditor Monitoring OFF disables allocator telemetry; the memory JSON API
  reports `{enabled:false}` rather than stale counters.
- Native API documentation states NULL/default OFF and opt-in behavior.

## Validation
- Extend `flvm#212` to verify disabled allocator stats do not increment and
  enabled stats resume counting.
- Run focused native memory telemetry test and targeted build.
- Confirm WASM-only task history remains behind `FLAT_WASM_BUILD`.
- No Native Monitoring UI is added.
