# Stage998 — DBLM Per-Handle Catalog Cache Performance Benchmark

## Goal

Measure the autocommit write-path cost of the per-handle global catalog-cache
policy introduced in Stage997:

- `indexCache: 0`: bypass the process-global immutable index-catalog cache.
- `indexCache: 1`: use the process-global immutable index-catalog cache.

The comparison uses identical fixture data and the same individual autocommit
update workload. It is an informational benchmark, not a timing-threshold test.

## Fixed workload

Default profile:

- 500,000 initial records.
- One READY JSON secondary index on the `state` field.
- 25,000 individual updates through `dblm.set(db, key, value)`.
- Each update is an independent autocommit operation.
- Default LMDB durability and synchronization settings.
- No `noSync`, no multi-update explicit transaction, and no transaction
  batching for the timed phase.

The fixture is inserted in a setup transaction and the secondary index is
built before the timer starts. These setup phases are intentionally excluded
from update timing.

Each mode gets a fresh isolated LMDB environment. The two modes use identical
keys, JSON values, update ordering, map size, row count, and update count.

## Measurement method

- Compile both FlatL program variants once; the only semantic difference is
  the literal `indexCache` option.
- Run one warm-up per mode by default; warm-up samples are not included.
- Run five measured rounds per mode by default.
- Alternate execution order on successive rounds to reduce fixed first/second
  run bias.
- Measure only the loop of 25,000 individual autocommit `dblm.set()` calls
  with `clock.now_us()`.
- Report median, nearest-rank P95, minimum, and maximum elapsed microseconds
  for each mode.
- Do not assert machine-dependent performance thresholds.

## Correctness checks per sample

After the timed loop:

1. Verify the READY index returns exactly `ROWS - UPDATES` keys for `ready`.
2. Verify it returns exactly `UPDATES` keys for `updated`.
3. Run `dblm.indexCheck(db, 'by_state')`.
4. Require `valid == true`, `checkedRecords == ROWS`, and zero
   `missingEntries` / `orphanEntries`.
5. Require the exact same expected final population for both cache modes.

Because both runs start from the same deterministic fixture and update the
same deterministic key range to the same JSON value, the checked final indexed
populations and index integrity establish equivalent benchmark outcomes.

## Added files

- `test/bench/dblm_index_cache_compare.sh`
- `test/cases/perf/047_dblm_index_cache_compare/case.toml`
- This stage plan and updates to the benchmark README and project plan indexes.

## Usage

```sh
bin/run_tests 'perf[47]' --categ=perf -v -e
```

Direct invocation:

```sh
sh test/bench/dblm_index_cache_compare.sh .
```

Supported overrides:

- `FLAT_DBLM_INDEX_CACHE_ROWS` (default 500000)
- `FLAT_DBLM_INDEX_CACHE_UPDATES` (default 25000; must be <= rows)
- `FLAT_DBLM_INDEX_CACHE_ROUNDS` (default 5; minimum 3)
- `FLAT_DBLM_INDEX_CACHE_WARMUPS` (default 1)
- `FLAT_DBLM_INDEX_CACHE_MAP_SIZE` (default 2147483648 bytes)

A smaller smoke profile can be used by setting all five variables.

## Validation

- `sh -n test/bench/dblm_index_cache_compare.sh` — PASS.
- Reduced Native profile: 2,000 records, 100 updates, 3 measured rounds,
  zero warm-ups — PASS for both policies and all six samples.
- Every reduced sample verified exact expected ready/updated populations and
  a valid index with zero missing/orphan entries.
- Full 500,000 / 25,000 workload remains to be run on the user's Termux device.

## Scope boundaries

- No changes to DBLM runtime or cache implementation.
- No changes to LMDB persistence, durability, sync, map-resize, or DBI lifecycle.
- No grouped transactions or disabled synchronization in the timed update
  phase.
- Does not measure Stage897 explicit-transaction-local cache performance.


## Stage998.1 — Visible benchmark progress (2026-12-15)

The benchmark now prints explicit compile/run phase markers and a periodic
heartbeat while each Native benchmark process is running. The heartbeat is a
process-liveness indicator, not a percentage estimate: fixture insertion,
index construction, timed updates, and correctness checks still execute inside
the same FlatL program and are not individually instrumented. This avoids
changing transaction boundaries or the measured workload.

- `FLAT_DBLM_INDEX_CACHE_HEARTBEAT_SECS` controls the heartbeat interval;
  default is 30 seconds and minimum is 1 second.
- Heartbeats identify cache mode, warm-up/measured sample, elapsed wait time,
  and that the child process is still running.
- The benchmark prints compile start/finish and run start/finish markers.
- Warm-up runs are no longer hidden; their phase and heartbeat output is
  visible, but warm-up timings remain excluded from statistics.
- No DBLM runtime, LMDB durability, transaction, fixture, or timing semantics
  changed.

Validation: shell syntax and whitespace checks passed. The full benchmark and
Termux runtime validation remain to be performed by the user.
