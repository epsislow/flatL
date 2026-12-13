# Stage966 – DBLM Posting Intersection Optimization

## Goal

Reduce work and temporary allocation in the N-way Key Tags posting intersection introduced in Stage958. Keep the existing persistent schema, planner eligibility, query semantics, and public APIs unchanged.

## Current bottlenecks addressed

1. Leapfrog alignment previously advanced a lagging atom group's sorted posting union one unique primary key at a time until it reached the current maximum candidate from the other groups.
2. `dblm_keytag_group_next()` allocated and copied a new primary-key buffer for every distinct candidate, even though its bytes already reside in a stable LMDB read-transaction page.
3. The final JSON membership probe allocated another candidate copy before probing JSON cursors and fetching the primary record.

## Implementation

### LMDB range seek

- Added `dblm_keytag_group_seek_at_least()`.
- For every active stream in a lagging atom group's min-heap, call `mdb_cursor_get(..., MDB_GET_BOTH_RANGE)` using the group's current target primary key.
- LMDB positions the DUPSORT cursor at the first duplicate value greater than or equal to the target.
- Streams with no remaining duplicate at or after the target are closed and removed.
- Rebuild the group's bounded min-heap from the repositioned cursors.
- Continue to use the existing sorted union and leapfrog intersection logic. `MDB_GET_BOTH_RANGE` is only a seek optimization; it does not change result ordering or candidate membership.
- Propagate LMDB cursor errors without converting them into allocation errors.

### Borrowed LMDB key views

- `dblm_keytag_group_next()` now returns a borrowed pointer to the primary-key bytes in an LMDB value instead of allocating and copying a new buffer.
- The caller consumes that view for comparisons, JSON `MDB_GET_BOTH` probes, primary-record lookup, and callback delivery before advancing that atom group again.
- The read transaction remains active throughout the operation. LMDB's read-transaction page stability keeps the returned bytes valid while other cursors in the same snapshot advance.
- Removed the extra candidate allocation/copy around JSON membership probes.
- No borrowed view is retained after its group advances or after the transaction ends.

## Correctness and bounds

- Each atom retains its existing min-heap of at most 256 matching tag-ID streams.
- Total matching streams remain bounded by `FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS` (256); atom count remains bounded by `FLAT_DBLM_MAX_INDEXES` (32).
- `MDB_GET_BOTH_RANGE` is used only on the existing `MDB_DUPSORT` postings DBI and uses the canonical 8-byte tag ID as the key.
- Duplicate primary keys across multiple canonical tag IDs remain deduplicated by `dblm_keytag_group_next()`.
- Same-field range atoms and multi-valued key tags remain supported.
- No LMDB schema, named DBI, canonical tag ID, posting key/value encoding, transaction semantics, or public API changes.

## Tests

- #182: skewed exact-atom intersection where one atom has many earlier postings and the other has one late candidate; verifies the common key is found with no fallback.
- #183: range atom union with multiple tag-ID streams and duplicate primary keys; verifies correct match and safe no-match termination after range seeks.
- Existing #156–181 cover Key Tags query semantics, equality fast path, AND/NOT candidate seeding, JSON cross-index intersection, pruning, and oversized JSON index values.

## Informational benchmark

`test/bench/dblm_keytag_posting_seek.sh` creates `ROWS` common-tag postings and one selective marker posting at the final primary key. It reports elapsed `find()` time, fallback state, and `postingKeysRead`.

A same-build comparison against Stage965 uses seven repeated `find()` measurements per data set. Results from this environment:

| Rows | Stage965 posting keys read | Stage966 posting keys read | Stage965 avg µs | Stage966 avg µs |
|---:|---:|---:|---:|---:|
| 10,000 | 10,002 | 3 | 2,201 | 2,637 |
| 50,000 | 50,002 | 3 | 5,700 | 2,241 |
| 100,000 | 100,002 | 3 | 10,865 | 1,443 |

The 10k case shows that the B-tree seek has a small fixed cost and can be slightly slower at this smaller scale. At 50k and 100k the avoided posting traversal dominates. Timings are informational and sensitive to page cache and host load; the deterministic result is that the seek path consumes only three posting keys for all three distributions instead of reading the full common-tag posting stream.

## Validation

- Native GCC build of `flvm` and `flc`: PASS (`jwt=0` build configuration).
- DBLM cases #145–183: 39/39 PASS.
- New skewed exact-atom test #182: PASS.
- New multi-stream range-union test #183: PASS.
- Skew benchmark verified on both Stage965 baseline and Stage966 at 10k, 50k, and 100k rows; posting read counts fell from 10,002 / 50,002 / 100,002 to 3 in each case.
- WASM/Emscripten validation is not claimed; `emcc` is unavailable in this environment.
