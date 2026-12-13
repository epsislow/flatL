# Stage962 – DBLM Key Tags Dictionary Prune

## Goal

Provide an explicit maintenance operation that removes unused canonical Key Tags dictionary records and stale hash/posting entries without changing the persistent DBI schema or the Key Tags encoding.

## API

`dblm.keyTagPrune(dbOrWriteTransaction)` returns:

- `dictionaryRecordsRemoved`: canonical tag records that had no remaining postings and were deleted.
- `hashEntriesRemoved`: stale hash-to-tag-ID entries removed, including the mapping for each pruned dictionary record and mappings whose ID is absent or whose canonical bytes do not hash to that key.
- `orphanPostingsRemoved`: posting entries whose primary record or canonical tag record is absent.

The operation requires `keyTagMode: 1`. It accepts a database handle or an explicit write transaction. Read-only transactions are rejected. When given a database handle, the operation owns one LMDB write transaction and commits atomically. When given an explicit write transaction, all changes remain inside the caller's transaction and are committed or aborted by the caller.

## Algorithm and safety

1. Scan posting entries and remove any whose primary key or tag ID has no corresponding record.
2. Scan canonical dictionary records and remove those with no remaining posting list. Remove the exact `(128-bit hash, tag ID)` pair before deleting the canonical record.
3. Scan the hash dictionary and remove entries whose tag ID is absent or whose canonical record does not hash back to the stored hash key.

All scans and changes occur in one LMDB write snapshot. LMDB serializes competing writers, so concurrent inserts/deletes cannot interleave with the maintenance pass. A later write that reintroduces a tag recreates its canonical record and hash mapping through the normal atomic posting-maintenance path. The operation does not rewrite IDs, renumber tags, alter READY/backfill metadata, or change any DBI/schema names.

The operation is a full sweep with work proportional to posting entries + dictionary records + hash entries, and therefore holds the LMDB writer slot for the duration. It is intended for explicit maintenance, not a hot-path operation. The API is idempotent: a second call with no intervening writes reports zero removals.

## Tests

DBLM case #173 verifies pruning unused dictionary records after delete, exact hash-entry removal, stable posting counts, idempotence, and transaction-local prune visibility followed by abort.

## Validation

- Full Native build: PASS (`make all CC=clang -j2`).
- DBLM suite available in the Stage961 source archive: 172/172 PASS in three bounded runs (#6 is absent from this archive snapshot; the project owner confirms #6 passes in their checkout).
- New DBLM case #173: PASS.
- Strict GCC syntax check: PASS (`-Wall -Wextra -Werror -Wno-error=unused-parameter`).
- Documentation generation: PASS (`make gen_doc_site`, 89 sections).
- WASM/Emscripten: not rebuilt in this environment because `emcc` is unavailable. The project owner confirmed the previous WASM/Emscripten workflow passes; Stage962 uses shared DBLM code and no platform-specific APIs, but this exact stage still needs their WASM build/test confirmation.
