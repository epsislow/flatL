# Stage1038 – DBLM get Direct FLJ1 Serializer

## Goal

Remove the intermediate `FlatValue` tree from `dblm.get()` for persistent
`jsonFormat:1` records while preserving the public return contract: a FlatL
STRING containing compact JSON text. `jsonFormat:0` remains unchanged.

## Implementation

`flat_native_dblm_get()` still calls `flat_dblm_get()` to obtain the stored
value. The runtime currently copies LMDB's `MDB_val` bytes into the task's
`FlatStringPool` and closes an implicit read transaction before returning.
The native wrapper then:

1. obtains the stored byte slice from the returned FlatL string;
2. opens and validates it with `flat_json_binary_open()`;
3. obtains the root view with `flat_json_binary_root()`;
4. serializes directly with `flat_dblm_bjson_stringify_view()` into a single
   temporary output buffer;
5. copies the final JSON text into the FlatL string representation.

This removes `flat_dblm_bjson_decode()` and the full `FlatValue` tree from the
`jsonFormat:1` get path. It intentionally does not yet remove the LMDB-to-pool
copy; that requires a separate lifetime-safe borrowed-value design.

## Compatibility

- Public API and return type are unchanged: `dblm.get()` returns JSON text.
- Format 0 remains byte-preserving and unchanged.
- FLJ1 validation remains mandatory before serialization.
- The current `strlen()` boundary is retained after serialization, matching
  the previous native `get()` behavior for embedded NUL bytes.
- Missing keys continue to return null.
- Serializer failures map to the existing `dblm.get` error path.

## Validation performed

- Native Clang rebuild of `bin/flvm`: passed (one existing LMDB unused-parameter warning).
- DBLM test #226: passed.
- New DBLM test #240: passed; covers sorted nested objects, empty object/array,
  null, booleans and ordinary string values.
- Standalone direct serializer C test: passed.
- JSON set/get benchmark smoke test: 100 records, 100 updates, 3 measured rounds,
  zero warmups; both formats reported correctness PASS.
- A broader DBLM selection was attempted but exceeded the available execution
  window before a summary could be obtained; it is not claimed as passing.
- A GCC full rebuild was attempted but timed out; no GCC build pass is claimed.

## Deferred work

Stage1039 should investigate eliminating the LMDB-to-pool copy. The current
implementation deliberately keeps the existing copied value because the
implicit read transaction is closed inside `flat_dblm_get()`; using
`MDB_val.mv_data` beyond that point would be unsafe.
