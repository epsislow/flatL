# Stage1012 — DBLM Binary JSON Encoder and Decoder

## Goal

Implement the standalone format-1 binary JSON codec against the Stage1011 record contract. This stage does not change `dblm.open()`, primary DBLM value storage, `dblm.set()`/`dblm.get()`, index maintenance, or persistent environment metadata.

## Implementation

- Add `flat_dblm_binary_json.h/.c` with caller-owned encoded buffers and a decoder that reconstructs `FlatValue` trees.
- Encode the fixed `FLJ1` envelope and recursively encode NULL, BOOL, NUMBER, STRING, OBJECT, and ARRAY nodes.
- Use little-endian integer fields and record-relative offsets. No native pointers or compiler-packed structs are persisted.
- Object and array directories carry explicit child offsets and lengths. Nested containers remain recursive.
- Preserve FlatL's parsed numeric class/storage payload, including signed/unsigned integer storage and F32/F64 values.
- Validate magic, version, flags, reserved fields, total length, node lengths, directory sizes, offsets, types, and recursion depth during decode.
- Add standalone C tests for all root kinds, nested objects/arrays, strings, number classes, and malformed/truncated records.

## Scope and known representation constraints

The codec consumes an already parsed `FlatValue`, so it does not parse JSON itself and is suitable for reuse by the later DBLM integration stage. It follows current FlatL collection constraints (`FLAT_OBJ_MAX_KEYS`, `FLAT_OBJ_KEY_MAX`, `FLAT_LIST_MAX_ELEMS`, and `FLAT_JSON_MAX_DEPTH`); this is not a new expansion of the language's in-memory JSON limits.

The current parser's number model is the fidelity boundary: integer and floating storage are retained as represented by `FlatValue`. Original numeric lexeme spelling (for example `1.0` versus `1e0`) is not retained by the current parser and therefore is not promised by this codec. Numeric semantic round-trip is tested through FlatL's JSON stringify behavior.

## Tests

`test/cases/dblm/218_binary_json_codec/` covers JSON parse → binary encode → binary decode → stringify, plus bad magic and truncation rejection. The test is registered as DBLM case 218 and can be run with:

```sh
bin/run_tests 'dblm[218]' --categ=dblm -v -e -o
```

## Non-goals

- No `jsonFormat` option or LMDB metadata changes.
- No storage migration or compatibility layer.
- No binary-aware secondary index extraction or path API.
- No changes to format 0 behavior.
