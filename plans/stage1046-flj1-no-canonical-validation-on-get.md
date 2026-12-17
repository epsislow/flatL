# Stage1046 – FLJ1 Round-Trip Contract Without GET-Time Canonical Validation

## Goal

Correct Stage1045 so canonical key ordering is guaranteed by the FLJ1 encoder and verified by tests, not revalidated on every read.

## Design

- Keep the existing structural/bounds validation in `flat_json_binary_open()` (header, offsets, lengths, node layout, depth, and safe child ranges).
- Keep `flat_json_binary_open()` as the fully validating entry point for untrusted/diagnostic paths, but remove canonical-order comparison from its recursive validator.
- Add `flat_json_binary_open_fast()` for internally generated DBLM values. It checks only the fixed FLJ1 envelope and root header; it does not walk the tree.
- Route `dblm.get()` and `dblm.getPath()` through fast-open. Container accessors enforce local directory/range checks as values are traversed, avoiding a separate recursive validation pass.
- Keep the encoder's recursive canonical bytewise ordering at the write/encode boundary.
- Keep the direct serializer's zero-sort, zero-fallback behavior: it emits entries in their stored directory order.
- Do not change FLJ1 wire layout, `dblm.set/get`, `jsonFormat:0`, LMDB durability, or autocommit.

## Regression contract

DBLM test #239:
- recursively checks that freshly encoded object directories are in canonical bytewise order, including nested objects inside arrays;
- performs encode -> decode-view -> encode and requires byte-for-byte identical FLJ1 output;
- compares the direct view serializer with the normal FlatValue JSON stringify result;
- does not expect `flat_json_binary_open()` to reject a structurally valid but noncanonical object solely because of key order.

The round-trip assertion is the test-time proof of the set/get representation contract. Production `dblm.get()` and `dblm.getPath()` use fast-open and do not perform a full recursive validation or canonical-order scan. Accessors retain local bounds checks to avoid exposing out-of-range memory. Full `flat_json_binary_open()` remains available for paths that explicitly require complete validation.

## Validation

Native build, focused case #239, and the full DBLM suite must be run on Termux. Benchmark Stage1045 against Stage1044 with the same workload and three measured rounds. This correction has no claimed runtime test pass until those runs complete.
