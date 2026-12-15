# Stage1002 — DBLM Index-Cache Catalog-Size Benchmark

## Goal

Measure whether the per-handle immutable catalog cache benefit becomes visible
as the number of READY index definitions grows, while preserving the
individual-autocommit update workload.

## Workload

- `FLAT_DBLM_INDEX_CACHE_INDEXES` selects 1–32 indexes (default 1), matching
  `FLAT_DBLM_MAX_INDEXES`.
- The first index is `by_state` on `state`; additional indexes target distinct
  fixed string fields (`f02` through `f32`).
- Initial records carry all selected fields. Updates change only `state` from
  `ready` to `updated`; every additional indexed field remains unchanged.
- Both cache modes use the same generated JSON, indexes, key range, updates,
  LMDB durability, and individual autocommit calls.
- All selected indexes are built and checked before and after the timed loop.
- Existing phase timings distinguish fixture insertion, index definition/build,
  index checks, and updates. Only update-loop time is used for cache comparison.

## Suggested matrix

Run `perf[47]` separately with `INDEXES=1`, `8`, `16`, and `32`. Start with a
small PC/WSL smoke workload (for example 2,000 rows and 100 updates, 3 measured
rounds, no warm-ups), then use a larger local workload if runtime remains
reasonable. Avoid repeating the large 100K+ device run on a thermally constrained
phone.

## Interpretation

The benchmark does not assert that caching must win. It tests whether the cost
of bypass catalog scanning grows with catalog definition count, while the
cache path continues to validate its epoch/generation and process the same READY
indexes. JSON parsing/extraction, per-index checks, changed `state` posting
maintenance, and per-update transaction commit remain part of both modes.

## Scope

Benchmark and documentation only. No DBLM runtime, catalog-cache, LMDB
persistence, transaction, durability, or index-maintenance behavior changes.
