# Stage1007 — DBLM Catalog Cache Diagnostics

## Goal

Isolate the cost of obtaining decoded secondary-index definitions inside
`dblm_index_defs_txn()` when comparing `indexCache=0` and `indexCache=1`.
Diagnostics are opt-in (`FLAT_DBLM_PERF_DIAG=1`) and do not change default
runtime behavior.

## Measurements

Extended `DBLM-PERF-DIAG` (stderr, emitted when the final handle for an
environment closes):

| Field | Meaning |
| ----- | ------- |
| `catalog_meta_ns` | Reading `catalog_epoch` and `catalog_generation` from `meta_dbi` on the global-cache path |
| `catalog_acquire_ns` | Total time in `flat_dblm_catalog_cache_acquire()` per request |
| `catalog_load_ns` | Time in `dblm_catalog_cache_load()` (cache miss population) |
| `catalog_direct_ns` | Cursor scan + decode on the direct / `indexCache: 0` path |
| `catalog_copy_ns` | `memcpy` from immutable cache version into stack `defs` |
| `catalog_tx_snapshots` | Uses of the Stage897 transaction-local catalog snapshot |
| `catalog_direct_requests` | Direct catalog scans (autocommit with `indexCache: 0` or first explicit-tx load) |
| `catalog_registry_hit_ns` / `catalog_registry_miss_ns` | Mutex + list work in the catalog registry (hit vs publish-after-load) |
| `catalog_cache_hits` / `catalog_cache_misses` | Registry fast-path hits vs loader invocations |

Existing counters (`catalog_loads`, `catalog_cache_requests`, `catalog_copy_bytes`,
etc.) are unchanged.

## Benchmark

`perf[50]` wraps the index-cache comparison benchmark with diagnostics enabled
and a smaller default workload (same overrides as `perf[48]` via
`FLAT_DBLM_INDEX_CACHE_*`). `perf[47]` remains the uncontaminated OFF/ON timing
comparison.

## Interpretation

- Compare `catalog_direct_ns` + `catalog_direct_requests` (mode 0) against
  `catalog_meta_ns` + `catalog_acquire_ns` + `catalog_copy_ns` + registry
  fields (mode 1) for the same `updates` count.
- `catalog_load_ns` should be negligible after the first request per
  epoch/generation.
- Diagnostic runs add locking and clock overhead; do not treat them as clean
  `perf[47]` substitutes.

## Validation

```sh
bin/run_tests 'perf[50]' --categ=perf -v -e -o
```