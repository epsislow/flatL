# Stage1004 — DBLM Performance Diagnostics

## Goal

Add opt-in, process-local measurements around DBLM hot paths without changing
LMDB data, transaction boundaries, index semantics, or the default execution
path. Diagnostics are enabled with `FLAT_DBLM_PERF_DIAG=1` and emitted as
`DBLM-PERF-DIAG|key=value...` records when the final handle for an environment
closes.

## Measurements

- Rebuild metadata reads: call count, FOUND/NOTFOUND counts, and accumulated
  monotonic elapsed nanoseconds.
- DBI registry lookup: lookup count, registry entries in list, and accumulated
  time spent in the diagnostic scan/lookup region.
- Catalog cache path: cache requests, epoch/generation metadata reads, loader
  invocations (cache population/load path), definitions copied, and copied
  bytes.
- `dblm.indexCheck`: calls, primary records extracted, stored postings visited,
  extraction calls, and total elapsed nanoseconds.

The counters are scoped to a process-local `FlatDblmGlobalEnv`. The diagnostic
report is emitted once, when the final local reference closes. `catalog_loads`
counts loader callbacks and is a useful cache-population proxy; it is not
presented as an exact cache hit/miss counter because the cache API does not
expose that distinction.

## Benchmark

Perf case #48 runs the existing index-cache comparison with diagnostics enabled.
It defaults to a small workload (2,000 rows, 100 updates, 8 indexes, 3 measured
rounds, no warmups, 256 MiB map) and keeps all settings overridable through the
existing `FLAT_DBLM_INDEX_CACHE_*` variables. The existing perf case #47 remains
the underlying correctness/timing workload and retains its default behavior
when diagnostics are disabled.

## Scope boundaries

This stage does not implement active-rebuild fast paths, remove catalog copies,
batch DBI registry locking, or rewrite `indexCheck`. The measurements are
intended to guide those later changes. Diagnostics are disabled by default;
when enabled, their locking and clock reads add overhead, so diagnostic runs
must not be used as uncontaminated performance comparisons.

## Validation

Run `bin/run_tests 'perf[48]' --categ=perf -v -e -o` after rebuilding the
native runtime. Also run the normal correctness suite with the environment
variable unset to confirm the default path remains quiet.
