# Stage881 — DBLM Index Materialization & Atomic Maintenance

## Scope

Stage881 turns Stage880's persistent JSON-path definitions into materialized secondary indexes. It deliberately does not expose index lookup or alter JSON_QUERY planning; those are follow-up work after the persisted index representation has been exercised.

## Native API

- `dblm.indexBuild(db, name) -> BOOL`: atomically create/backfill the named index and publish READY state. Calling it on an already READY index is idempotent.
- `dblm.indexList(db)` now returns `{name,path,unique,ready}`.

## Storage and extraction

- Each materialized index uses an internal named LMDB DBI under the reserved `__flat_dblm_idx_` namespace. DBI handles are loaded into the process-wide environment registry on environment open and reused for write maintenance.
- Non-unique indexes use `MDB_DUPSORT`, with the original primary key as the duplicate value. Unique indexes store one primary key per typed scalar key.
- Scalar keys have explicit type tags: STRING, NUMBER and BOOL remain distinct. Strings retain exact bytes; numbers use a normalized IEEE-754 binary64 representation with negative zero canonicalized; booleans use one byte.
- A dot-separated path traverses JSON objects only. Missing paths, malformed/non-object JSON and unsupported leaves (null/object/array) produce no index entry.
- The catalog uses a versioned READY marker. `indexBuild` creates the named DBI, scans the primary DBI, backfills all supported values, and publishes READY in one LMDB write transaction. A duplicate in a unique index aborts the whole build and leaves the definition not READY.

## Write consistency

- `dblm.set` removes the prior extracted entry and inserts the new extracted entry for every READY index before writing the primary value, all in the same LMDB transaction.
- `dblm.del` removes the prior extracted entries and primary record in the same transaction. Deleting a missing key is unchanged and does not touch indexes.
- Unique collisions are preflighted across READY indexes before index mutations and fail with `dblm.index.unique`.
- Explicit write transactions use the same maintenance path; the updates remain part of the caller's transaction and are committed/aborted with it.
- Internal named-DBI descriptors remain hidden from public KV access, cursor iteration, scans and counts.
- Dropping a READY definition also drops its materialized DBI.

## Tests

- #33 unique index backfill and uniqueness enforcement on later writes.
- #34 duplicate unique values abort backfill without publishing READY.
- #35 set replacement and delete release/update unique values atomically.
- #36 READY metadata persists across close/reopen and continues enforcing writes.
- #37 aborting an explicit write transaction rolls back its primary and secondary changes.
- #38 dropping and rebuilding a materialized index reuses the same definition name safely.
- #39 committing an explicit write transaction publishes its secondary index changes.

## Non-goals

- No `dblm.indexLookup` yet.
- No JSON_QUERY index planner or predicate acceleration.
- No online/chunked backfill; one atomic write transaction is used.
- No array indexing, wildcard paths, null indexing or compound indexes.
