# Stage888 — DBLM Packed Candidate Arena

## Goal

Reduce allocator overhead and temporary memory for multi-index JSON_QUERY intersections, especially when candidate sets contain many long primary keys. Keep the public API and query semantics unchanged.

## Implementation

- Candidate descriptors now store a byte offset and key length rather than an individually allocated key pointer.
- Primary-key bytes are appended to one geometrically grown arena. The candidate descriptor vector and byte arena grow independently, with overflow checks on size calculations.
- The first posting list is already bytewise ordered by LMDB `MDB_DUPSORT`; the planner preserves this order and removes the redundant `qsort` pass.
- Merge comparison and final primary-record retrieval resolve key pointers from the arena plus the stored offset. In-place descriptor compaction therefore does not move or individually free key bytes.
- The arena is released once the query operation finishes. Existing candidate-count cap, bitmap membership, early termination, transaction snapshots, selector behavior, pagination and full JSON_QUERY verification remain unchanged.

## Tests

- #65: 50 long primary keys force arena growth beyond its initial allocation; checks ordered find results, final key, count and multi-index intersection equivalence.
- Existing #54–#64 cover intersection correctness, pagination, snapshots, selectivity, early termination and merge cursor behavior.

## Validation

- Native build (`flvm`, `flc`, `run_tests`) and plugin shared-library build.
- Focused DBLM suite `dblm[1-5,7-65]`.
- JSON_QUERY regression suite `json[44-50]`.
- Documentation generation and Emscripten-conditional host syntax/source-manifest checks.
- No full FlatL suite; no claim of an actual Emscripten build unless `emcc` is available.
