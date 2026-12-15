# Stage1001 — DBLM Benchmark Warm-up Statistics Correction

## Problem

The Stage1000 benchmark appended warm-up timings to the same files used for
median/P95/min/max summaries. A run configured with one warm-up and five rounds
therefore reported six samples, despite the plan stating warm-ups are excluded.

## Change

- Keep running warm-ups for cache/filesystem/runtime stabilization.
- Keep warm-up phase markers and output visible.
- Do not append `warmup-*` elapsed times to measured sample files.
- Mark sample output with `included=0` for warm-ups and `included=1` for measured
  rounds.

## Validation

- `sh -n test/bench/dblm_index_cache_compare.sh`.
- Static check: warm-up branch does not append; measured branch does.
- Runtime smoke requires the user's built `bin/flc` and `bin/flvm`; not run in
  this patch-generation environment.
