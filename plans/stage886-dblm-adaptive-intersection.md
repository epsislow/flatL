# Stage886 — DBLM Adaptive Intersection & Early Termination

## Goal

Reduce work and peak temporary memory during multi-index JSON_QUERY intersections without changing the public DBLM API or query semantics.

## Implementation

- After selectivity ordering, a zero-cardinality equality posting immediately proves the AND candidate set is empty. The planner returns an empty result without opening an index lookup cursor or allocating a candidate array.
- Candidate materialization stores only copied primary keys. It no longer duplicates every JSON payload into separately allocated temporary memory.
- After intersection is complete, the planner fetches each surviving primary value through `flat_dblm_get()` using the same effective LMDB transaction handle, then performs the full JSON_QUERY evaluation.
- While scanning a subsequent posting list, the callback counts newly matched candidates. As soon as every current candidate has been observed, it returns the normal early-stop signal to `flat_dblm_index_lookup()`; no remaining duplicates are visited.
- Candidate sets are compacted after each intersection pass, releasing keys that are no longer in the intersection. The next pass therefore processes only survivors.
- The single-index streaming path, candidate cap, selector filtering, bytewise result ordering, pagination and explicit transaction snapshot behavior remain unchanged.

## Tests

- #63: skewed posting lists intersect correctly, preserve large JSON payloads, and retain count/find pagination semantics while the narrow posting is used as the initial candidate set.
- Existing #60 continues to cover zero-cardinality estimates; the fast path is now taken before candidate materialization.

## Validation

- Native build (`flvm`, `flc`, `run_tests`) and plugin shared-library build.
- Focused DBLM suite `dblm[1-5,7-63]`.
- JSON_QUERY regression suite `json[44-50]`.
- Documentation generation and Emscripten-conditional host syntax/source-manifest checks.
- No full FlatL suite; no claim of a real Emscripten build unless `emcc` is available.
