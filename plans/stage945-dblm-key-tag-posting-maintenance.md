# Stage945 — DBLM Key Tags index foundation and atomic posting maintenance

## Goal

Create persistent Key Tags posting storage and maintain it atomically with DBLM primary-key writes and deletes when `keyTagMode: 1` is enabled. Keep Stage943 scan-based query evaluation authoritative; do not introduce a READY state or planner use of postings in this stage.

## Internal storage

- The settings record advances from Stage944 format `FKT1`/version 1 to `FKT2`/version 2 when opened by Stage945. Stage945 accepts and upgrades `FKT1`; older Stage944 binaries reject `FKT2` rather than exposing the new internal DBI descriptors as public primary records.

- `__flat_dblm_keytags_v1`: `MDB_DUPSORT` postings. The key is an 8-byte stable tag ID; duplicate values are primary-key bytes.
- `__flat_dblm_keytag_hash_v1`: `MDB_DUPSORT` lookup from a fixed 128-bit hash to tag IDs. Hash matches are only candidate buckets; each candidate is checked against the complete canonical tag bytes.
- `__flat_dblm_keytag_records_v1`: normal DBI mapping tag ID to full canonical tag bytes. Canonical tag bytes are stored as values, so the encoded representation may exceed LMDB's key-size limit even though the primary key itself remains subject to that limit.
- The next tag ID is persisted in `__flat_dblm_keytag_settings_v1` under `nextTagId`. IDs are monotonic within a database generation and reset on `dblm.reset()`.

Canonical tag encoding includes the type byte, ASCII field name and a NUL separator, followed by one Boolean presence byte, an 8-byte big-endian Integer payload, or UTF-8 String bytes. The dictionary verifies complete canonical bytes after hash lookup, so hash collisions do not affect correctness.

## Atomic maintenance

- With mode 1, `dblm.set()` parses the primary key and ensures one posting per distinct parsed tag and primary key. Repeated tags in one key are already deduplicated by the Stage941 parser; repeated writes are idempotent (`MDB_NODUPDATA`).
- `dblm.del()` removes the exact primary-key duplicate from every tag posting.
- Streaming deletion paths (`delPrefixKeys`, `delWhere`, `clear`) use the same posting removal helper inside their existing write transaction.
- Explicit transaction commit publishes primary data, postings, and dictionary allocations together; abort rolls them all back.
- `#` opt-out keys create no tag records or postings. Mode 0 writes do not touch the Key Tags DBIs.
- Individual deletes and `clear()` retain dictionary entries but remove all corresponding postings. `reset()` drops/recreates the postings, hash, and record DBIs and removes `nextTagId`, while preserving the persistent mode setting.
- Internal DBI descriptor accounting in `dblm.count()` / total-record statistics includes all six DBLM internal named DBIs.

## Migration and query behavior

No postings are generated for legacy keys when mode 1 is first enabled. The existing upgrade validation still guarantees that those keys are parseable. Stage943's scan remains the query source of truth; postings are not consulted by `find`, filtered `count`, or `delWhere` planning in this stage. Incremental backfill, durable progress, consistency verification, READY publication, and planner integration are deferred to Stage946 and later.

## Tests

- Case 148: verify posting and dictionary DBI flags/counts, duplicate suppression, shared tags, delete maintenance, and explicit transaction abort using a raw LMDB verifier.
- Case 149: verify prefix deletion and clear remove postings, then reset recreates empty posting/dictionary DBIs.
- Case 150: verify mode 0 does not create postings or tag dictionary entries.
- Case 151: verify a mode-0 to mode-1 upgrade does not backfill pre-existing keys.
- Case 152: verify a 512-byte canonical tag is stored as a dictionary value even though it exceeds LMDB maximum key size.
- Case 153: verify Stage944 `FKT1` settings are upgraded to Stage945 `FKT2` on open.
- Re-run all DBLM tests, including Stage943 and Stage944 cases.

## Scope exclusions

No Key Tags query planner, backfill, READY state, new public stats API, `delWhere()` planner changes, or Native/FLEditor examples.
