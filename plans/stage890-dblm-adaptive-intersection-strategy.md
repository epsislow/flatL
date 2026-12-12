# Stage890 — DBLM Adaptive Intersection Strategy

## Goal

Choose a temporary membership representation for each multi-index intersection pass using the current candidate cardinality, observed selectivity from the preceding pass, and average primary-key length. Preserve exact JSON_QUERY semantics and the same transaction snapshot across Native and WASM.

## Implementation

- Candidate sets of at most 64 entries use a 64-bit inline membership bitmap; no per-pass bitmap allocation is needed.
- Larger sets compare an estimated sparse-survivor footprint against the heap bitmap footprint. The estimate includes expected survivor descriptors and average primary-key bytes, derived from the packed candidate arena.
- The first intersection has no observed overlap ratio and conservatively uses the dense bitmap representation.
- After a pass, the planner records its actual survivor ratio. It uses that measured ratio, bounded by the next index's exact posting cardinality, to estimate the following overlap.
- Very sparse passes collect only matched key descriptors and bytes in a compact arena. Dense passes use a byte bitmap and compact the existing candidate descriptor vector in place.
- Sparse buffers grow geometrically and are bounded by the existing 262,144 candidate cap. Allocation/overflow failure abandons index planning and safely falls back to the primary scan.
- The planner still uses ordered LMDB posting traversal, early termination, exact key comparisons, the same read snapshot, and complete JSON_QUERY evaluation for every final candidate.
- No public DBLM API or on-disk index format changes.

## Tests and benchmarks

- #66: tiny candidate sets use the inline membership path while preserving exact results.
- #67: dense three-index intersection preserves result count and bytewise key ordering.
- #68: skewed values and long primary keys preserve exact find/count results.
- `test/bench/dblm_adaptive_intersection.sh` compares uniform, dense and highly skewed distributions. `FLAT_DBLM_BENCH_ROWS` controls dataset size; the default 5,000 rows creates a sufficiently selective skewed case to exercise the sparse representation.

## Validation

- Native build and DBLM focused tests `dblm[1-5,7-68]`.
- JSON_QUERY regression `json[44-50]`.
- Small benchmark smoke run with `FLAT_DBLM_BENCH_ROWS=2000`.
- Documentation generation and Emscripten-conditional host syntax/source-manifest checks.
- No full FlatL suite; no claim of an actual Emscripten build unless `emcc` is available.

## Stage891 calibration follow-up

Stage891 removes key-length weighting from the membership decision because both sparse and bitmap paths reference the same packed primary-key arena. Its calibrated comparison accounts for the sparse position-vector growth bound and survivor descriptor compaction versus bitmap allocation and a full candidate-descriptor pass. The first pass remains bitmap-based until an observed overlap ratio is available. See [Stage891 — DBLM Intersection Cost Model Calibration](stage891-dblm-intersection-cost-calibration.md).
