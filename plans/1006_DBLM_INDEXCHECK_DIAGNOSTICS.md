# Stage1006 — DBLM indexCheck Diagnostics

## Goal

Separate the cost of the two `dblm.indexCheck()` calls from update-loop timing
and expose the LMDB cursor operations used by Stage1005. Compare the same checks
under `indexCache=0` and `indexCache=1`.

## Changes

- Add opt-in counters for `MDB_GET_BOTH`, `MDB_SET`, and cursor `MDB_NEXT`
  operations performed inside `flat_dblm_index_check()`.
- Extend the existing `DBLM-PERF-DIAG` record with those counters.
- Add `perf[49]`, a dedicated wrapper around the existing index-cache benchmark.
  It retains the pre- and post-update phase timing records and runs both cache
  modes against the same fixture configuration.
- Keep diagnostics disabled by default. `perf[47]` remains unchanged and is
  the clean update-loop comparison.

## Interpretation

The benchmark emits `pre_update_index_check` and `post_update_index_check`
phase durations separately for each mode and round. The final per-environment
diagnostic record reports aggregate cursor-operation counts across the checks
in that benchmark process. It does not claim per-phase operation counts.

## Correctness boundaries

No indexCheck algorithm, integrity pass, LMDB data, transaction behavior,
durability, cache semantics, or index maintenance behavior is changed.

## Validation

Run:

```sh
bin/run_tests 'perf[49]' --categ=perf -v -e -o
```

For controlled comparisons, hold rows, updates, indexes, rounds, warmups, and
map size constant. Compare phase timings by mode and round; compare cursor
operation totals as supporting evidence. `perf[47]` remains the uninstrumented
timing baseline.
