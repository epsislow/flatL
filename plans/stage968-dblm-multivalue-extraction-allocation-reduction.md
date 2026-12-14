# Stage968 – DBLM Multi-Value Extraction Allocation Reduction

## Goal

Reduce allocator/reallocator churn when extracting distinct scalar keys from array-valued JSON secondary-index paths. Preserve extracted values, deduplication, index write ordering, rollback behavior, public APIs, and persistent LMDB layout.

## Implementation

- `DblmExtractedKeys` now tracks a descriptor-array capacity separately from its live key count.
- Pointer and length arrays start at capacity 4 and grow geometrically (doubling) until they can hold the next distinct key.
- Capacity arithmetic is guarded against `size_t` overflow.
- The previous implementation called `realloc()` on both descriptor arrays for every distinct extracted value. The new implementation requires only logarithmically many growth operations as the number of extracted values increases.
- Per-key encoded buffers are still individually allocated and freed. This stage does not claim to eliminate those allocations or optimize the O(N²) duplicate check.
- No public API, LMDB schema, named DBI, key encoding, posting encoding, or index semantics change.

## Regression coverage

DBLM case #185 indexes a 32-distinct-value array with duplicates both within the array and across records. It verifies lookup cardinalities, integrity counts, overwrite removal/insertion, deletion, and final index consistency.

## Benchmark

`test/bench/dblm_multivalue_extraction.sh` builds a configurable array (8–512 distinct values), materializes a READY multi-value index, and measures repeated overwrites in one explicit transaction. Five runs on this host with 128 distinct values and 2,000 overwrites reported 184.15, 189.48, 190.71, 194.61, and 194.78 µs per overwrite (median 190.71 µs). These values are an informational Stage968 baseline only; no before/after speedup is claimed. The benchmark does not directly count allocator calls and has no machine-dependent threshold.

## Validation

- All 184 DBLM cases present in the Stage968 archive pass; case #6 is absent from the source snapshot.
- Bounded test ranges: #1–5 and #7–40 (39/39), #41–80 (40/40), #81–120 (40/40), #121–144 (24/24), and #145–185 (41/41).
- New case #185 passes, including multi-value deduplication and index integrity checks.
- Native GCC `flvm` and `flc` builds pass. Native `list` and `math` plugins were built for the test/benchmark execution.
- Native TF-PSA-Crypto dependency was built before rerunning cases whose integration test link targets require it.
- Strict GCC and Clang syntax checks for `src/lib/flat_dblm_runtime.c` pass with `-Wall -Wextra -Werror -Wno-unused-parameter`.
- WASM/Emscripten was not run because `emcc` is unavailable in this environment.
