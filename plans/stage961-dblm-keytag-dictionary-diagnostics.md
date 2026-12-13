# Stage961 – DBLM Key Tags Dictionary Diagnostics

## Goal

Expose a read-only diagnostic snapshot of the Key Tags dictionary and posting DBIs so applications and tests can inspect dictionary cardinality and basic consistency without opening LMDB internals.

## API

`dblm.keyTagStats(dbOrTransaction)` returns:

- `keyTagMode`: persistent mode value (currently `1` for this API).
- `tagRecords`: number of canonical tag records in `keytag_records`.
- `hashEntries`: number of hash-to-tag-ID entries in `keytag_hash` (DUPSORT duplicate entries included).
- `postingEntries`: number of primary-key postings in `keytag_postings`.
- `tagsWithoutPostings`: canonical dictionary records whose tag ID has no posting list. This is expected after deletes because dictionary records are retained.
- `orphanPostings`: posting entries whose primary key is absent from the primary DBI.

The API uses the same LMDB snapshot as an explicit transaction when passed a transaction handle. For a database handle, it opens a read-only transaction. It rejects handles opened with `keyTagMode: 0` because the Key Tags DBIs are not an enabled feature in that mode.

## Implementation

- Add a `FlatDblmKeyTagStats` runtime result structure and `flat_dblm_keytag_stats()` API.
- Read DBI cardinalities with `mdb_stat()`.
- Scan canonical tag records and probe postings to count dictionary records with no postings.
- Scan postings and probe the primary DBI to count orphan postings.
- Expose the result as `dblm.keyTagStats(dbOrTransaction)`.
- No repair, compaction, dictionary deletion, schema migration, or persistent metadata changes are performed.

## Tests

DBLM case #172 covers populated dictionary counts, retained dictionary entries after deletion, tags without postings, zero orphan postings, and transaction-local visibility followed by abort.

## Validation

- Native Clang build: PASS (`make all CC=clang -j2`).
- DBLM suite in this uploaded archive: 171/171 available cases PASS (#6 is absent from the archive snapshot; the project owner confirms it passes locally).
- Documentation generation: PASS (`make gen_doc_site`).
- Strict GCC syntax validation: recorded below after the final check.
- WASM/Emscripten: not independently rebuilt here because `emcc` is unavailable. The project owner confirmed the existing WASM/Emscripten workflow works; this stage adds a shared native DBLM API and should be included in the next project-side WASM build.
