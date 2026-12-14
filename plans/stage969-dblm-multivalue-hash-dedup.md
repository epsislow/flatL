# Stage969 – DBLM Multi-Value Hash Deduplication

## Goal

Reduce the quadratic duplicate-check cost when extracting distinct scalar keys from array-valued JSON secondary-index paths. Preserve extracted-key order, exact byte equality, index write ordering, rollback behavior, public APIs, and persistent LMDB layout.

## Implementation

- `DblmExtractedKeys` now owns a temporary open-addressed hash table whose slots store extracted-key indices.
- Hashing uses a local FNV-1a 64-bit hash; every hash match is confirmed by exact encoded-key length and `memcmp()`, so collisions cannot merge distinct keys.
- The table uses power-of-two capacities and linear probing, maintaining a maximum load factor of 75%.
- Capacity grows geometrically and rehashing reuses the already-owned key buffers. Duplicate values are checked before a possible growth, avoiding unnecessary table expansion for repeated array elements.
- The original insertion order in `keys[]` / `lens[]` is unchanged. Individual encoded key buffers remain separately allocated; an arena allocator is deliberately deferred because extraction ownership and cleanup are shared across write, rebuild, and validation paths.
- The existing persistent Key Tags dictionary hash and all LMDB key/tag encodings are unchanged. No public API or persistent schema changes.

## Regression coverage

DBLM case #186 builds a secondary index over 512 distinct array values plus repeated values. It verifies index integrity, distinct entry cardinality, and lookups at both ends of the value range. Existing case #185 continues to cover overwrite and delete maintenance; case #79 covers array-valued index semantics.

## Benchmark

Used the existing `test/bench/dblm_multivalue_extraction.sh` with 128 distinct values and 2,000 overwrites. Five Stage969 runs measured 161.55, 132.01, 144.47, 142.66, and 160.71 µs per overwrite (median 144.47 µs). The Stage968 recorded baseline for the same workload on this host was 190.71 µs median. This is an informational comparison (about 20.1% lower median); it has no machine-dependent pass threshold. A separate 512-value / 500-overwrite run measured 813.10 µs per overwrite.

## Validation

- Targeted DBLM regression range `#79, #182–186`: 6/6 PASS after the final implementation.
- New case #186 passes with 512 distinct values and repeated values.
- Native GCC `flvm` and `flc` builds PASS.
- Strict GCC and Clang syntax checks for `src/lib/flat_dblm_runtime.c` PASS (`-Wall -Wextra -Werror -Wno-unused-parameter`).
- A broader DBLM run was attempted in bounded ranges, but the first range exceeded the execution time limit; no full-suite pass is claimed for this stage.
- WASM/Emscripten was not run because `emcc` is unavailable in this environment.
