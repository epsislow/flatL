# Stage1041 – DBLM get profile precision and callback control

## Goal

Make the Stage1040 `FLAT_DBLM_GET_PROFILE` diagnostics precise enough to distinguish the FLJ1 get path without changing normal behavior when profiling is disabled.

## Changes

- Keep phase durations as raw nanoseconds (`uint64_t`) and convert only when the benchmark prints aggregate totals and averages in microseconds.
- Use shared timestamps at sequential phase boundaries in the runtime path to reduce clock reads and avoid artificial gaps.
- Add explicit `format=1` to every profile record. The borrowed-view callback is used only for FLJ1; the prior 16,000 samples were format1 reads including warmup, not a mixture of format0 and format1.
- Split native callback work into FLJ1 view open, malloc, serialization, `strlen`, inline result construction, pool adoption, and FlatValue reference setup.
- Measure installation of the callback-produced FlatValue into the VM output slot separately.
- Measure an indirect no-op callback control on the same borrowed value. This diagnostic call runs only when profiling is enabled and is reported separately from the real callback.
- Aggregate profile output by layer, format, and phase; retain fractional microseconds for totals and averages and min/max in nanoseconds.

## Interpretation

`runtime|callback_ns` is an inclusive measurement of the actual native callback. Native phase measurements are nested inside it and must not be added to it. `callback_control_ns` measures the indirect no-op callback control and its minimal timing boundary, not the cost of the full runtime dispatch machinery.

Profiling adds an extra no-op callback and clock reads; use it for diagnosis only. Run the ordinary benchmark again without `FLAT_DBLM_GET_PROFILE` for performance comparisons.

## Validation

- Native build of `bin/flvm`.
- DBLM regression tests #226, #240, and #241.
- Manual execution of test #241 with profiling enabled to verify nanosecond records and callback control output.
- Shell syntax check and archive/patch integrity checks.
