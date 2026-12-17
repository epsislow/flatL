# Stage1042 – DBLM FLJ1 serializer profiling

## Goal

Continue the ordinary `dblm.get()` investigation after Stage1041 showed that FLJ1 JSON serialization dominates the measured native callback. Keep allocator behavior unchanged; Stage1041 measured `malloc()` at about 0.127 us per call, far below the serializer's about 4.741 us per call.

## Profiling controls

- `FLAT_DBLM_GET_PROFILE=0` or unset: profiling disabled.
- `FLAT_DBLM_GET_PROFILE=1`: Stage1041 callback/runtime profiling.
- `FLAT_DBLM_GET_PROFILE=2`: Stage1041 profiling plus detailed FLJ1 serializer profiling.

Detailed serializer output uses the existing `DBLM-GET-PROFILE` record prefix with `layer=serializer`, so the benchmark's existing nanosecond aggregation includes it.

## Serializer measurements

The profiled serializer reports per-call nanoseconds and counters for:

- FLJ1 values and type lookup time.
- Objects, member count, heapsort time, comparator count, and object member lookup time.
- Arrays, item count, and iterator-next time.
- Strings, source bytes, and JSON string escaping/output time (including object keys).
- Numbers and `flat_snprintf("%.17g", ...)` formatting time.

The normal serializer calls the same implementation with a NULL profile pointer. No clock reads or counter updates are performed in that path.

## Tests and validation

- Extend standalone test #239 to compare profiled output with the established JSON output and verify profile counters are populated.
- Native Clang build.
- GCC `-Wall -Wextra -Werror` syntax validation for modified C files.
- DBLM tests #240 and #241 with `FLAT_DBLM_GET_PROFILE=2`.
- Direct format-1 get smoke test confirms `layer=serializer` diagnostic records.

The full set/get benchmark was attempted in this environment but did not complete its format-1 sample; no full benchmark result is claimed. Run the benchmark on Termux to obtain representative detailed profiles.

## Scope

This stage adds diagnostics only. It does not change serializer algorithms, output semantics, `malloc()` strategy, LMDB durability, transaction behavior, or public DBLM APIs.
