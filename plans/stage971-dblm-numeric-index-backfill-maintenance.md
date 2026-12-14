# Stage971 — DBLM Numeric Key Index Backfill & Atomic Maintenance

## Scope

Complete the Stage970 numeric Key Tags foundation with a persistent, resumable backfill and transactional posting maintenance. Keep the public query planner unchanged: numeric range and `between` predicates continue to use the established Key Tags dictionary scan until a later stage integrates the ordered DBI into candidate planning.

## Persistent representation

- Numeric posting DBI: `__flat_dblm_numeric_keytags_v1`, opened with `MDB_DUPSORT`.
- Posting key: UTF-8 field bytes, one zero separator, then the 8-byte big-endian signed-order encoding from `flat_dblm_numeric_key_encode()`.
- Posting value: primary key. Duplicate values are naturally sorted by LMDB.
- Backfill metadata key in the Key Tags settings DBI: `numericIndexBackfill`.
- Metadata magic/version: `NIB1`; it stores state, processed count, total estimate, cursor length, and the last committed primary-key cursor.
- `numericIndexState`: `1` means BUILD_REQUIRED/BUILDING; `2` means READY. READY is published in the same LMDB write transaction as the final batch and its metadata.

## APIs

- `dblm.numericIndexBuild(db)`: create or resume the persistent backfill. Idempotent; does not reset a saved cursor.
- `dblm.numericIndexBuildStep(db, batchSize)`: process at most 1,000,000 primary DBI rows per call; accepted batch range is 1–1,000,000.
- `dblm.numericIndexBuildStatus(db)`: read-only progress/status operation; returns NOT_FOUND, BUILDING, or READY.

## Atomic maintenance

Integer-tag postings are updated through the same LMDB transaction as primary records:

- New `set()` inserts numeric postings.
- Existing-key overwrite preserves the immutable primary-key-derived postings. During BUILD_REQUIRED/BUILDING, it also performs idempotent posting maintenance so the backfill cannot miss a key that has already passed the cursor.
- `del()`, `delPrefixKeys()`, `delWhere()`, and `clear()` remove corresponding postings transactionally.
- Explicit transaction abort rolls back numeric postings together with primary data.
- `reset()` drops/recreates the numeric DBI, removes numeric backfill metadata, and resets `numericIndexState` to BUILD_REQUIRED.
- `clear()` preserves READY because the index is empty and subsequent writes continue maintaining it.

The backfill is idempotent (`MDB_NODUPDATA`) and does not need a delta journal: live writes/deletes maintain the numeric DBI while the scan repairs pre-existing records. Cursor/progress and postings are committed atomically per batch. A close/reopen resumes from the last committed cursor.

## Safety boundaries

- Only Integer Key Tags are written to the numeric DBI; Boolean and String tags remain in the existing Key Tags dictionary/postings.
- The DBI is not used by the query planner in Stage971. No query may assume it is complete until `numericIndexState` and NIB1 metadata are both READY.
- Signed order covers the complete int64 range through sign-bit-flipped big-endian encoding.
- A field name plus separator plus 8-byte value must fit LMDB's key-size limit; an over-limit posting causes the enclosing write/backfill transaction to fail rather than silently omit the value.

## Tests

- #194: resumable backfill across close/reopen; concurrent live set/delete; integer ordering and posting contents inspected directly in LMDB; explicit write transaction abort; READY metadata publication.
- #195: clear preserves READY while removing postings; reset removes the backfill state and recreates the numeric DBI; fresh backfill rebuilds the posting.
- Existing #187–193 retain option persistence, FKT migration, alias, shared-handle and signed-int64 encoding coverage.

## Validation

- DBLM #1–77: 76/76 pass (#6 is absent from the source snapshot).
- DBLM #78–144: 59 pass; #78, #124, #125, #127–130, and #133 could not link because `bin/tf-psa-crypto-native/core/libtfpsacrypto.a` is absent from this environment.
- DBLM #145–195: 51/51 pass.
- Total executable DBLM cases passing in these ranges: 186; eight auxiliary cases blocked by the missing TF-PSA static library; #6 absent.
- Native GCC build (`make flvm flc jwt=0`): PASS.
- GCC and Clang strict syntax checks for `flat_dblm_runtime.c`, `mod_dblm.c`, and `native_dispatch.c`: PASS.
- Documentation generation (`make docs`, 89 sections): PASS.
- WASM/Emscripten: not run because `emcc` is unavailable in this environment.
