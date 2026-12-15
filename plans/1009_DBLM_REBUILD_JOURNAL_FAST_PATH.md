# Stage1009 — DBLM Rebuild Journal Fast Path

## Goal

Skip rebuild-delta journal preflight and update work during `set`/`del` when no
index has active online-rebuild metadata in `rebuild_dbi`.

## Behavior

- `FlatDblmGlobalEnv::rebuild_journal_active` holds a process-local count of
  index rebuild meta records (excluding `\0seq` and `\0orphans` keys).
- The counter is seeded on environment open, incremented when a new rebuild
  starts, decremented on stop/drop/publish cleanup/reset, and refreshed from an
  `mdb_stat`/`mdb_get` snapshot when zero but LMDB still has meta entries.
- When the fast path applies, `dblm_index_update_record_ex` omits the
  per-index `dblm_rebuild_journal_check_limit` and `dblm_rebuild_journal_update`
  loops.

## Diagnostics

With `FLAT_DBLM_PERF_DIAG=1`, `rebuild_journal_fast_skips` counts how many
updates used the fast path.

## Correctness

- If another process publishes rebuild metadata while the local counter is
  zero, the next `dblm_rebuild_journal_needed()` call resynchronizes from LMDB
  before skipping.
- Online rebuild journal tests (`dblm/111`–`114`, `083`) remain the authority
  for active-rebuild semantics.

## Validation

```sh
make bin/flvm
bin/run_tests 'dblm/111' 'dblm/112' 'dblm/083' -v
FLAT_DBLM_PERF_DIAG=1 sh test/bench/dblm_catalog_cache_diagnostics.sh .
# expect rebuild_meta_calls=0 and rebuild_journal_fast_skips ~= updates on bench DBs without rebuild
```