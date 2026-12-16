# Stage1037 – FLJ1 Direct Serializer Performance Validation

## Goal

Validate that the direct FLJ1-to-JSON serializer is a useful performance improvement over the previous `FLJ1 decode -> FlatValue tree -> JSON stringify` path, and remove avoidable algorithmic overhead before integrating it into `dblm.get()`.

## Changes

- Replaced repeated-minimum object member selection (O(n²)) with in-place heapsort of 16-bit member indices (O(n log n)).
- Kept sorting allocation-free. The index workspace is bounded by `FLAT_OBJ_MAX_KEYS` and avoids retaining a large per-member structure at each recursive level.
- Added a maximum-size (128-member) object regression case to the serializer parity test.
- Added `test/bench/dblm_flj1_serializer_compare.c` and `bench-dblm-bjson-serializer`.
- The benchmark compares complete direct setup (`flat_json_binary_open` validation + root view + direct serialization) against the previous decode + stringify path. Both paths use the same encoded document and output buffer. It performs one warm-up and three measured rounds.

## Validation

- `make -j2 CC=clang jwt=0 test-dblm-bjson-serializer TEST_BIN=/tmp/flatl-bjson-serializer-test`: passed.
- Test output: `dblm-binary-json-direct-serializer-ok`.
- `make -j2 CC=clang jwt=0 bench-dblm-bjson-serializer BJSON_BENCH_ITERATIONS=500`: passed.
- Benchmark input: one nested document with 64 object members (30,506 FLJ1 bytes); 500 serializations per measured round.
- Direct path times: 223,035; 229,829; 226,305 µs.
- Decode + stringify times: 313,177; 316,505; 326,981 µs.
- Median direct time: 226,305 µs. Median decode + stringify: 316,505 µs. Direct path was 28.5% faster for this synthetic serializer microbenchmark.
- GCC `-Wall -Wextra -Werror -fsyntax-only` on the serializer, benchmark, and test sources: passed.

## Interpretation and limits

The 28.5% result is a serializer-path microbenchmark, not an end-to-end `dblm.get()` result. It excludes LMDB lookup and the current LMDB-to-pool copy. The direct path includes FLJ1 validation/open; the old path includes FLJ1 decode and JSON stringify. End-to-end gains must be measured after `dblm.get()` integration.

## Scope boundaries

- No changes to `dblm.get()`, `dblm.getPath()`, `dblm.find()`, public APIs, or LMDB transaction lifetime.
- No changes to JSON text format (`jsonFormat:0`) or LMDB durability.
