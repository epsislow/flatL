# Stage1010 — DBLM DBI Registry Batch Open

## Goal

Reduce per-update overhead from secondary-index DBI resolution in
`dblm_index_update_record_ex()`.

## Changes

- **Per-environment registry lists**: DBI registry entries are chained on
  `flat_dblm_dbi_registry_env[global_index]` instead of one process-wide list,
  so lookup and txn ref accounting scan only handles for the open LMDB
  environment.
- **Batch open**: `dblm_index_open_ready()` acquires `dblm_global_mutex` once
  and resolves every READY index DBI via `dblm_index_dbi_open_locked()`.
- **Diagnostics**: `registry_batch_opens` counts batch open operations;
  `registry_entries_in_list` now reflects per-environment list size at batch
  time (not N × global list walks).
- **`max_key_size`**: read once per `dblm_index_update_record_ex()` before
  index extract loops.

## Correctness

Registry generation/retirement semantics are unchanged; only data-structure
partitioning and lock scope differ.

## Validation

```sh
make bin/flvm
bin/run_tests 'dblm[083]' 'dblm[073]' 'dblm[038]' -v
FLAT_DBLM_PERF_DIAG=1 sh test/bench/dblm_catalog_cache_diagnostics.sh .
```