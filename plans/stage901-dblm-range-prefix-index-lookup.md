# Stage901 — DBLM Range and Prefix Index Lookup

## Scope

Add ordered STRING range and prefix lookups over READY secondary indexes while preserving the existing exact `dblm.indexLookup()` API.

## APIs

- `dblm.indexLookupPrefix(dbOrTransaction, name, prefix, limit?, offset?)`
- `dblm.indexLookupRange(dbOrTransaction, name, start, end, limit?, offset?)`

Both return a `LIST<STRING>` of primary keys. `limit` and `offset` follow the exact lookup convention. Calls accept DB handles and explicit transaction handles, and therefore observe the same LMDB snapshot as other DBLM operations.

## Semantics

- Prefix matching is bytewise over STRING index values. An empty prefix matches all STRING postings.
- Range matching is inclusive and bytewise: `start <= indexedValue <= end`.
- Results are ordered by encoded index value and then primary key, matching LMDB's ordered duplicate index representation.
- Multi-value indexes participate naturally: each indexed STRING element has its own posting, with per-record duplicate values already deduplicated by index maintenance.
- Numeric and BOOL range comparisons are intentionally not supported in this stage. Existing numeric/BOOL exact lookups remain unchanged.
- Prefix lookup seeks to the lower bound with `MDB_SET_RANGE` and stops at the first key that no longer has the prefix. Range lookup seeks to its lower bound and stops after the inclusive upper bound. Neither scans primary records.

## Validation

DBLM test #80 covers prefix matches, inclusive range endpoints, ordering, pagination, empty prefix, multi-value postings and visibility of uncommitted index updates inside a write transaction, followed by rollback.

Runnable example: `examples/dblm/16_range_prefix_index_lookup.fl`.
