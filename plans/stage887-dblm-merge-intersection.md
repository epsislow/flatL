# Stage887 — DBLM Merge-Based Intersection

## Goal

Reduce CPU work and temporary memory in multi-index JSON_QUERY intersection while preserving the existing planner contract and public API.

## Implementation

- Candidate primary keys are already sorted bytewise after collecting the most selective posting list. LMDB `MDB_DUPSORT` emits the primary-key duplicate data in the same bytewise order.
- Subsequent posting lists are now intersected with a monotonic merge cursor. Each posting key advances the candidate cursor only forward; this replaces a binary search per posting with a linear merge pass.
- If a posting key sorts beyond the final candidate, the callback stops immediately because no later duplicate can match. It also stops when every current candidate has been observed.
- Candidate membership is tracked in a compact bitset rather than an integer flag and alignment padding in every candidate record. The bitset is allocated per pass and released after in-place compaction.
- Candidate records retain only a primary-key pointer and length. Rejected keys are freed during compaction, and surviving keys remain bytewise ordered.
- Full JSON_QUERY evaluation, selector filtering, pagination, explicit transaction snapshots, the eight-index limit and the 262,144 candidate cap remain unchanged.

## Tests

- #64: the selective candidate keys occur late in a larger posting list; verifies monotonic cursor advancement, result ordering and count semantics.
- Existing #54–#63 cover multi-index intersection, selectivity ordering, zero-cardinality short-circuit, explicit transaction snapshots, skewed postings and large payloads.

## Validation

- Native build (`flvm`, `flc`, `run_tests`) and plugin shared-library build.
- Focused DBLM suite `dblm[1-5,7-64]`.
- JSON_QUERY regression suite `json[44-50]`.
- Documentation generation and Emscripten-conditional host syntax/source-manifest checks.
- No full FlatL suite; no claim of an actual Emscripten build unless `emcc` is available.
