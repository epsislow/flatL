# Stage1044 – FLJ1 Serializer Optimization

## Scope

Optimize the `jsonFormat:1` FLJ1-to-JSON serializer without changing the FLJ1 on-disk format, the public `dblm.set/get` contract, JSON output bytes, LMDB durability, or `jsonFormat:0` behavior.

## Changes

1. Canonicalize object-member order during FLJ1 encoding. The encoder writes each object's directory in bytewise key order, moving the ordering work to the `set()`/encode path instead of repeating it on every `get()`.
2. Stage1045 supersedes the temporary compatibility fallback from this stage: FLJ1 v1 now requires canonical bytewise object-key order, and the direct serializer iterates the directory without checking or sorting it. No released FLJ1 data exists, so unsorted legacy representations are intentionally unsupported.
3. String serialization now copies ordinary byte spans in bulk and emits escape sequences only for quote, backslash, LF, CR, and TAB. The exact escaping behavior, including the existing embedded-NUL behavior, is preserved.
4. Stage1045 updates DBLM test #239 to reject an unsorted FLJ1 object directory instead of sorting it as a legacy compatibility path.

## Validation performed in the build workspace

- `test-dblm-bjson-serializer`: PASS (`dblm-binary-json-direct-serializer-ok`).
- `test-dblm-bjson-codec`: PASS (`dblm-binary-json-codec-ok`).
- Strict standalone compile of `src/lib/flat_dblm_binary_json.c` with `-Wall -Wextra -Werror`: PASS.
- Direct FLJ1 serializer benchmark: 3 measured rounds, 200 iterations per round; correctness PASS. This compares direct FLJ1 serialization with the prior decode-plus-stringify route, not Stage1043 versus Stage1044.
- Full native VM relink and complete DBLM suite were not completed in this workspace. Stage1044 remains a candidate pending the user's Termux build, full DBLM suite, and `dblm_json_set_get_compare.sh` benchmark.

## Termux validation

After applying Stage1044, rebuild using the normal project build procedure, run `bin/run_tests dblm -v -o`, and run the existing three-round set/get comparison:

```sh
sh test/bench/dblm_json_set_get_compare.sh "$PWD"
```

Recommended benchmark defaults remain 2,000 rows, 3 measured rounds, 1 warmup, 256 MiB map, default LMDB durability, and individual autocommit writes. Capture the full output so we can inspect insert/update/get_seq/get_reverse timings and serializer profile counters.
