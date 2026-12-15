# Stage1000 — DBLM Index-Cache Benchmark Phase Timing

## Goal

Diagnose long-running `perf[47]` samples without changing the compared DBLM
workload or the timed update interval. The benchmark previously exposed only a
child-process heartbeat, which proved liveness but did not identify whether the
process was inserting the fixture, building/checking the index, executing the
timed updates, performing lookups, or closing the database.

## Changes

Add explicit `DBLM-INDEX-CACHE-PHASE` start/finish records inside each FlatL
benchmark program for:

- `db_open`
- `fixture_insert` (write transaction begin and all fixture inserts)
- `fixture_commit` (commit and record-count check)
- `index_define`
- `index_build`
- `pre_update_index_check`
- `updates`
- `lookup_ready`
- `lookup_updated`
- `post_update_index_check`
- `db_close`

Every finished phase reports `elapsed_us` from `clock.now_us()`. The existing
`DBLM-INDEX-CACHE` record remains the authoritative update-loop measurement and
is emitted with the same `t0`/`t1` boundaries as before. Phase start records are
printed before their timers begin; finish records are printed after their
phase timers stop. Existing correctness assertions, sample order, fixture,
transaction boundaries, update order, durability, and summary calculations
remain unchanged.

Because phase markers are emitted by the FlatL child, the existing live PTY
output and heartbeat make the last entered phase visible during a long run. A
heartbeat remains a process-liveness signal, not a progress percentage.

## Scope

- Benchmark and documentation only; no DBLM runtime or LMDB changes.
- No changes to the number or ordering of operations in a sample.
- No changes to the timed 5,000/25,000 individual autocommit update loop.
- No changes to default LMDB durability or transaction boundaries.
- No new timing thresholds or pass/fail performance assertions.

## Validation

- `sh -n test/bench/dblm_index_cache_compare.sh`.
- `git diff --check`.
- Verify the existing `DBLM-INDEX-CACHE|...|elapsed_us=` output and verification
  marker remain unchanged for the runner's parser.
- Run a reduced Native `perf[47]` profile and confirm all phase markers appear
  for both modes and every sample, while correctness checks still pass.
- Termux validation is to be performed by the user; do not infer device
  performance from the Linux validation host.
