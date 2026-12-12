# Stage897 – DBLM transaction-local index catalog cache

## Goal

Reduce repeated secondary-index catalog work in batches of writes grouped in an explicit transaction, without introducing a new batch API or changing persistence formats.

## Implementation

- Extend each explicit transaction with a lazily allocated cache of validated `FlatDblmIndexDef` records.
- The first `set` or `del` in a write transaction reads the catalog using that transaction's LMDB snapshot and caches the result.
- Later writes in the same transaction reuse the cached definitions instead of opening and scanning the catalog cursor again.
- DBI handles are still resolved through the process-wide DBI cache; unique preflight, old/new JSON extraction, and atomic index updates remain unchanged.
- The cache is transaction-local, not environment-global. It therefore cannot leak newer catalog definitions into an older read snapshot or survive a schema change between transactions.
- Cache memory is allocated only when a transaction performs its first indexed write and is released on commit, abort, or runtime teardown.
- Implicit convenience writes through a DB handle retain their current one-operation transaction behavior.

## Compatibility

- No new FlatL API.
- No persistent catalog/index format changes.
- No change to unique constraint behavior or transaction atomicity.
- No schema operation is permitted inside the active same-thread write transaction, as before.

## Validation

- DBLM test #75 covers multiple inserts, updates and deletes in one explicit transaction, integrity checks, a drop/redefine/rebuild between transactions, and abort cleanup.
