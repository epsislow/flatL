# Stage1005 — DBLM indexCheck Performance Optimization

## Goal

Reduce avoidable LMDB cursor work in `dblm.indexCheck()` while preserving its
snapshot, completeness, and integrity semantics. The check must continue to
report missing postings and orphan postings, including non-unique duplicate
keys and unique indexes.

## Changes

1. Hoist `mdb_env_get_maxkeysize()` out of the per-record extraction loops and
   resolve it once for the check.
2. For non-unique `MDB_DUPSORT` indexes, replace `MDB_SET` followed by a
   `MDB_NEXT_DUP` scan with `MDB_GET_BOTH`, seeking the exact
   `(index_key, primary_key)` posting pair. Unique indexes retain their
   `MDB_SET` + value comparison because their DBIs are not necessarily
   `MDB_DUPSORT`.
3. Reuse the already-open primary cursor for second-pass primary-key lookups
   (`MDB_SET`) instead of calling `mdb_get()` for each stored posting.

## Correctness boundaries

- Keep both passes: first detects missing expected postings; second detects
  orphan or mismatched stored postings.
- Keep one LMDB transaction snapshot for the complete check.
- Do not change index encoding, persisted data, transaction durability, or
  index maintenance behavior.
- Preserve unique-index value comparison and non-unique exact duplicate
  semantics.

## Validation

Run focused DBLM cases `072_index_integrity_check`, `079_multi_value_indexes`,
`080_index_range_prefix_lookup`, and `186_large_multivalue_hash_dedup`, then
run the full DBLM suite and compare perf case #47 with diagnostics disabled.
The Stage1004 `perf[48]` remains the diagnostic baseline; do not use its
instrumented timings as an uncontaminated performance comparison.

Validation status at patch creation: static C syntax and patch checks pending;
no runtime test result is claimed until run on the user's native build.
