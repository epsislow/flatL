# Stage895 — DBLM secondary-index integrity check

## Scope

Add a read-only API to validate a materialized secondary index against the primary DBI. The operation must use one LMDB transaction snapshot and accept both a DB handle and an explicit transaction handle.

## API

`dblm.indexCheck(dbOrTransaction, name) -> OBJECT`

Fields:

- `valid`: true only when there are no missing/orphan postings and expected/actual totals agree.
- `checkedRecords`: number of non-internal primary records inspected.
- `expectedEntries`: number of primary records that produce a supported scalar for the configured JSON path.
- `actualEntries`: number of stored secondary-index postings.
- `missingEntries`: expected postings not found in the secondary index.
- `orphanEntries`: postings whose primary key is missing or whose current primary value no longer produces that exact typed index key.

A stale posting with a still-existing primary key can be counted as both missing and orphaned. This keeps both directions of the comparison explicit.

## Implementation

- Validate catalog metadata and READY state, and verify that the named DBI has the expected DUPSORT configuration.
- First pass scans primary records, extracts typed scalar keys using the same JSON-path extraction routine as index build/maintenance, and checks for each exact posting.
- Second pass scans every posting and verifies its primary record and extracted typed key.
- Skip the internal named-DBI descriptor in the primary DBI.
- Do not modify the catalog, primary records, or secondary index; do not attempt automatic repair.
- Support explicit transaction snapshots, including uncommitted writes in a write transaction.

## Tests and example

- Test #72 validates unique and non-unique indexes, records with missing indexed paths, exact counters, and visibility of uncommitted indexed writes inside a write transaction. It also confirms abort restores the prior check result.
- Runnable example: `examples/dblm/13_index_integrity_check.fl`.

## Compatibility

No persistent format changes. Existing index build, update, delete, lookup and planner behavior remains unchanged.
