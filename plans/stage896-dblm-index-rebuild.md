# Stage896 – DBLM atomic secondary-index rebuild

## Goal

Provide an explicit maintenance operation to rematerialize an existing READY secondary index from authoritative primary records without dropping its definition or exposing an empty/partial index to readers.

## API

- `dblm.indexRebuild(db, name) -> BOOL`
- Requires an existing READY index; unbuilt definitions continue to use `dblm.indexBuild()`.
- `dblm.indexBuild()` remains idempotent for READY indexes.

## Transaction semantics

- Uses the existing schema-operation write transaction path.
- Clears the named index DBI and repopulates it from the primary DBI in the same LMDB write transaction.
- Leaves catalog definition and READY state intact.
- Commit publishes the replacement atomically. Existing readers keep their prior LMDB snapshot; later readers see the rebuilt index.
- Any failure aborts the transaction, preserving the previous committed index contents.
- Unique indexes are rebuilt using the same typed extraction and uniqueness constraints as initial builds.
- Same-thread explicit write transactions are rejected with `dblm.index.write_active`, consistent with other schema operations.

## Scope

- No automatic repair in `indexCheck()`.
- No index format or catalog migration.
- No query planner changes.
- No batch-build API.

## Validation

- DBLM test #73 covers READY unique and non-unique rebuilds, lookup equivalence, integrity checks, unchanged `indexBuild()` idempotency, and subsequent set/delete maintenance.
