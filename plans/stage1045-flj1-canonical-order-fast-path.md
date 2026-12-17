# Stage1045 – FLJ1 Canonical-Order Invariant and Serializer Fast Path

## Goal

Remove the FLJ1 direct serializer's per-object order check and legacy heapsort fallback. FLJ1 has not been released and there are no existing user databases containing older FLJ1 values, so backward compatibility with unsorted FLJ1 directories is not required.

## Design decisions

1. FLJ1 v1 object directories produced by the encoder are in strictly increasing bytewise key order.
2. The FLJ1 encoder remains the sole writer and sorts each object recursively during encoding.
3. `flat_json_binary_open()` performs the existing structural/bounds validation only; it does not rescan canonical key order. The read/GET path trusts the writer invariant.
4. The direct serializer accesses object entries in directory order. Remove the sortedness scan, index array, heapsort helpers, and compatibility fallback.
5. Keep `jsonFormat:0`, the public `dblm.set/get` contract, JSON output bytes, LMDB durability, autocommit, and the FLJ1 byte layout unchanged.

## Tests

- Extend DBLM test #239 to inspect canonical ordering recursively for objects nested inside objects and arrays, and to verify encode -> decode -> encode byte-for-byte round-trip.
- Mutate an encoded object's directory to make it unsorted and verify that `flat_json_binary_open()` rejects the document.
- Keep existing byte-for-byte serializer round-trip, subtree, number, escaping, capacity, and large-object coverage.

## Validation status in the build workspace

- `gcc -Wall -Wextra -std=c11 -Iinclude -D_GNU_SOURCE -fsyntax-only src/common/flat_json_binary.c`: PASS.
- Same syntax-only check for `src/lib/flat_dblm_binary_json.c`: PASS.
- Test #239 source syntax check with `-Isrc/lib`: PASS.
- Full `make -j2` was attempted twice but did not finish within the available build window; no runtime test or complete native build pass is claimed here.
- Termux validation is required before considering Stage1045 complete.

## Termux validation

```sh
make -j2
bin/run_tests 'dblm[239]' -v -o
bin/run_tests dblm -v -o
```

After correctness validation, rerun the same three-round `dblm_json_set_get_compare.sh` benchmark to measure the removal of the serializer order scan. Timing thresholds remain informational.


## Stage1046 correction

Stage1045 initially added canonical-order checks to `flat_json_binary_open()`. This was unnecessary work on the GET path and is removed in Stage1046. Canonical order is asserted in tests on freshly encoded values; production open/get retains structural bounds and layout validation but performs no canonical-order scan. The #239 round-trip test verifies that encode (set-side representation) -> decode (get-side representation) -> encode reproduces identical canonical FLJ1 bytes.
