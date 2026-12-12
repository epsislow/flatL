# Stage891 — DBLM Intersection Cost Model Calibration

## Goal

Calibrate the adaptive sparse/bitmap choice against the actual per-pass allocations and descriptor work. Preserve query semantics, candidate ordering, the 262,144 candidate cap, and the same LMDB snapshot for Native and WASM.

## Cost model

Both representations use the same packed primary-key arena. Therefore primary-key byte length is not a per-pass membership cost and is excluded from the choice.

- Sparse: conservatively bound the geometrically grown `uint32_t` position vector, then account for copying the matched candidate descriptors during in-place compaction.
- Bitmap: account for the byte bitmap and scanning/compacting the full candidate descriptor array.
- The first intersection remains bitmap-based because no observed overlap ratio exists yet. Subsequent passes estimate overlap from the previous observed survivor ratio, bounded by the next posting's exact cardinality.
- Sets of at most 64 candidates continue using the inline 64-bit bitmap without a heap allocation.
- Overflow or allocation failure continues to fall back safely to the primary scan.

## Coverage

- DBLM #69: 1,024 long-key records, three correlated indexes; the first pass retains 100 candidates and the next selective pass retains 3. Checks `find`, `count`, key order and long-key correctness.
- `test/bench/dblm_intersection_matrix.sh`: 2/4/8 index queries with short keys and 2/4 index queries with long keys. Each query is repeated five times; timings are informational, not pass/fail thresholds.

## Matrix observation

On the development host with 2,048 short-key records and 1,024 long-key records, one sample run reported:

| Key class | Indexes | Result count | Five-query elapsed (µs) |
|---|---:|---:|---:|
| Short | 2 | 204 | 27,363.0 |
| Short | 4 | 3 | 2,417.7 |
| Short | 8 | 3 | 2,435.6 |
| Long | 2 | 102 | 7,186.8 |
| Long | 4 | 3 | 1,918.3 |

These are one-run observations on the current host, not portable performance claims or a before/after comparison. The matrix verifies workload coverage and result consistency; repeat on the target Termux device for hardware-specific calibration.
