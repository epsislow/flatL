# Stage1008 — DBLM Catalog Cache Fast Path

## Goal

Cut per-update overhead when `indexCache=1` by combining catalog identity meta
reads, avoiding `memcpy` of decoded index definitions on cache hits, and
reusing a process-local catalog lease between autocommit updates.

## Behavior

- **`catalog_version` meta key** (16 bytes: epoch + generation) is written
  alongside legacy `catalog_epoch` / `catalog_generation` keys. Readers use
  `dblm_catalog_identity_get()` with fallback to the legacy pair for older
  databases; `dblm_catalog_meta_open_init()` backfills `catalog_version` when
  missing.
- **`DblmIndexDefsView`** exposes `const FlatDblmIndexDef *defs` for the
  update path. On global cache hits, defs point into the registry-owned buffer
  (`flat_dblm_catalog_cache_defs`); stack storage is used only for direct scan
  or explicit-transaction snapshots.
- **`catalog_lease_*` on `FlatDblmGlobalEnv`** keeps one registry reference
  while epoch/generation are unchanged. Each update takes an operation ref via
  `flat_dblm_catalog_cache_try_acquire()` and releases it in
  `dblm_index_defs_view_clear()`. Lease is dropped on generation change and
  environment close (before `flat_dblm_catalog_cache_clear()`).
- **Registry fast path**: after a cold load, subsequent updates hit
  `try_acquire` without running the loader.

## Diagnostics

With `FLAT_DBLM_PERF_DIAG=1`:

- `catalog_meta_reads` increments **once** per cache request (combined identity
  read).
- `catalog_copy_ns` / `catalog_copy_bytes` stay near zero on steady-state
  cache hits (no defs memcpy).

## Correctness

- Identity is still read from the same LMDB read transaction that drives the
  update; generation bumps invalidate the lease and force a fresh acquire.
- Explicit caller-owned transactions continue to use the tx-local defs cache or
  direct catalog scan (`use_global_cache` only when `tx_owner` is NULL).

## Validation

```sh
make bin/flvm
bin/run_tests 'dblm[213]' 'dblm[217]' -v
bin/run_tests 'perf[50]' --categ=perf -v -e
FLAT_DBLM_PERF_DIAG=1 sh test/bench/dblm_catalog_cache_diagnostics.sh .
# expect catalog_meta_reads ~= updates, catalog_copy_bytes ~ 0 on warm cache
bin/run_tests 'perf[47]' --categ=perf -v
```