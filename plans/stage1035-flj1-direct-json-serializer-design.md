# Stage1035 – FLJ1 Direct JSON Serializer Design

## Status

Design and implementation plan only. This stage does not change runtime behavior, public DBLM APIs, `dblm.get()`, `dblm.getPath()`, or JSON_QUERY result materialization.


**Superseded ordering constraint (Stage1045):** FLJ1 has not been released and no stored FLJ1 data requires backward compatibility. All FLJ1 v1 object directories are now required to be strictly ordered by bytewise key comparison. `flat_json_binary_open()` rejects unsorted or duplicate adjacent keys, the encoder guarantees the invariant recursively, and the direct serializer iterates entries in place without sorting or a legacy fallback. The earlier requirement to accept unsorted FLJ1 directories is no longer applicable.

## Context and current `dblm.get()` behavior

For a database opened with `jsonFormat: 1`, the current `flat_native_dblm_get()` path in `src/lib/mod_dblm.c` is:

1. `flat_dblm_get()` reads the LMDB value and copies the stored FLJ1 bytes into the task's `FlatStringPool` (or inline storage when small).
2. `flat_native_dblm_get()` obtains the stored byte view with `dblm_value_view()`.
3. `flat_dblm_bjson_decode()` reconstructs the complete document as a `FlatValue` tree.
4. `flat_json_stringify()` serializes that tree into a temporary `malloc()` buffer.
5. The temporary JSON text is copied into the `FlatStringPool` (or stored inline), and the previous FLJ1 result is released.
6. The public result is a FlatL STRING containing JSON text. This is the established API contract and must not change.

For `jsonFormat: 0`, `dblm.get()` returns the stored JSON text STRING without the FLJ1 decode/stringify path.

## Existing reusable FLJ1 facilities

`include/flat_json_binary.h` and `src/common/flat_json_binary.c` already provide read-only non-owning views and accessors:

- `flat_json_binary_open()` validates the complete FLJ1 document without allocating or copying.
- `flat_json_binary_root()` returns a view of the root value.
- Type and scalar accessors expose null, bool, number metadata, and string slices.
- Object and array accessors/iterators expose children and key slices without reconstructing `FlatValue` collections.
- A `FlatJsonBinaryValue` can represent a nested subtree while referring to the original document bytes.

The view is valid only while its source byte buffer remains alive and unchanged. `flat_json_binary_close()` does not own or free that buffer.

`src/lib/flat_dblm_binary_json.c` already contains the FLJ1 codec and depends on FlatL number support. It is the likely home for an internal DBLM-facing direct serializer, rather than adding FlatValue/runtime dependencies to the generic `flat_json_binary` common API.

## Proposed serializer responsibility

Implement an internal serializer that accepts a validated `FlatJsonBinaryValue` view and writes JSON text directly to a caller-provided output buffer. It must support both:

- the root view, for the complete document used by `dblm.get()`;
- any valid nested view, for later reuse by `dblm.getPath()` and selected JSON_QUERY result values.

The serializer must not:

- create a `FlatValue` tree;
- allocate FlatStringPool slots or FlatCollectionPool objects;
- copy source strings or object keys into temporary owned values;
- depend on LMDB or DBLM transaction state.

The serializer may use bounded stack metadata for object key ordering and a caller-owned output buffer. It should not allocate memory per node.

Candidate internal API (final naming/signature to be confirmed during implementation):

```c
int flat_dblm_bjson_stringify_view(const FlatJsonBinaryValue *view,
                                   char *out, size_t out_capacity,
                                   size_t *out_length);
```

A successful call writes a NUL-terminated JSON string and reports its byte length excluding the terminator. It fails on insufficient capacity, invalid arguments/view, unsupported/corrupt node data, or depth overflow. The caller owns the output buffer. The API does not allocate or retain the output.

A separate size-measure pass may be added if needed to determine exact capacity. It must use the same traversal and escaping rules as the write pass. Do not introduce a guessed `stored_len * N` capacity as a permanent contract.

## Compatibility requirements

The direct serializer must initially reproduce the output semantics of `flat_json_stringify()` in `src/common/value_json.c`, not merely produce semantically equivalent JSON.

1. **Null and booleans:** emit `null`, `true`, and `false`.
2. **Strings:** preserve the existing escaping behavior in `json_escape_append()`: escape quote, backslash, LF, CR, and TAB; other bytes are currently copied as-is. Any proposal to improve control-character escaping is a separate compatibility decision, not an incidental part of this optimization.
3. **Object member order:** `flat_json_stringify()` sorts keys with `qsort()` and `strcmp()` before writing. FLJ1 serialization must reproduce that order even if the stored member order differs. FLJ1 keys are validated as non-empty, NUL-free byte strings with a maximum length of 127 bytes. Sorting must use the same bytewise C-string ordering.
4. **Arrays:** preserve serialized element order.
5. **Numbers:** the current buffer-based `flat_json_stringify()` path uses `flat_number_as_f64()` and `flat_snprintf("%.17g", ...)` for every number. The direct serializer must reproduce this exact path initially. Do not substitute `flat_number_format_decimal_string()` or the FILE-based stringify path: those have different whole-number formatting behavior and could change output for large integers.
6. **Depth:** respect the existing JSON stringify depth limit (`FLAT_JSON_MAX_DEPTH`, currently 128) and FLJ1 validation depth limit.
7. **Whitespace:** emit compact JSON with no extra whitespace.
8. **Result type:** callers continue to return a FlatL STRING containing JSON text. FLJ1 remains an internal storage representation, not a public FlatL value type.
9. **Format 0:** no behavior or implementation change in this workstream.

### Compatibility issue to resolve explicitly

The current `flat_native_dblm_get()` uses `strlen(json_text)` after `flat_json_stringify()`. The current escaping helper copies embedded NUL bytes rather than escaping them, so an input string containing `\u0000` may cause the observed result to be truncated by `strlen()`. The new serializer naturally knows its output length. Before integrating it, add a focused regression probe and decide whether the first integration must preserve the truncation exactly or whether this should be treated as a separately documented bug fix. Do not silently change this edge case as part of the performance optimization.

## Object key ordering without per-node allocation

A direct traversal cannot assume FLJ1 object entries are already in the order expected by `flat_json_stringify()`. The implementation must order keys before emitting an object.

The FLJ1 object limit is 128 keys and key length is at most 127 bytes. Candidate approaches:

- bounded per-object stack metadata containing key slices and child views, sorted with a comparator equivalent to `strcmp()`; or
- repeated minimum/next-key selection, trading bounded extra comparisons for a smaller recursive stack frame.

Choose the approach after measuring stack use at maximum nesting depth. Avoid heap allocation for every object. The comparator must handle byte slices and lengths safely while matching C `strcmp()` ordering for validated NUL-free keys.

## Number formatting design constraint

FLJ1 stores number class, storage kind, and payload bits. The serializer should construct only a temporary scalar `FlatValue` on the stack (not a tree), populate its number fields using the same decoding rules as `node_decode()`, then call `flat_number_as_f64()` and `flat_snprintf()` exactly as `flat_json_stringify()` does. This reuses the established locale-independent number formatting behavior and avoids duplicating numeric conversion rules.

## Error handling and validation

- The public/internal serializer entry point accepts a `FlatJsonBinaryValue` produced by `flat_json_binary_root()` or an accessor on a successfully opened document.
- `flat_json_binary_open()` already validates the complete document. The serializer must still check every accessor return code and every output-capacity calculation for overflow.
- No partial output may be reported as success. On failure, return an error and leave `out_length` unset/zero; the output buffer may contain a partial prefix and is not usable.
- The serializer must not retain the view or source pointer after returning.
- No LMDB pointer lifetime behavior is changed in this stage. The initial caller continues to serialize from the existing copied FLJ1 buffer.

## Test design for the implementation stages

The serializer implementation stage should add focused C-level tests comparing direct output against `flat_json_stringify()` over a decoded equivalent `FlatValue`, using generated FLJ1 fixtures. Include:

- null, both booleans, integer and floating-point values;
- large signed/unsigned integer payloads and F32/F64 values;
- strings with quote, backslash, LF, CR, TAB, UTF-8 multibyte sequences, empty strings, and embedded NUL probe;
- empty and populated objects/arrays;
- objects inserted in non-sorted key order, including prefix-related keys and non-ASCII UTF-8 keys;
- deeply nested values at and beyond the supported depth;
- maximum object key count and maximum key length;
- nested subtree views, including scalar, object, array, and string views;
- undersized output buffers and arithmetic overflow boundaries;
- malformed FLJ1 documents rejected by `flat_json_binary_open()`.

The comparison should be byte-for-byte, including output length, except for the embedded-NUL behavior while the compatibility decision above remains open.

## Downstream integration boundaries

These are deliberately out of scope for this design-only stage:

- `dblm.get()`: later use the root view and return the same JSON text STRING.
- `dblm.getPath()`: later use the selected subtree view and return JSON text STRING for that subtree. Current implementation navigates FLJ1 directly but calls `flat_dblm_bjson_decode_view()` before stringifying.
- `dblm.find()` / JSON_QUERY: predicate evaluation is already direct over FLJ1. Only result materialization may later use the serializer. `count()` and `delWhere()` should remain untouched unless profiling identifies a separate need.
- LMDB borrowed views: a later, separate stage may remove the current LMDB-value-to-pool copy. That requires an explicit transaction-owning view/lifetime design and is not part of the serializer itself.

## Stage acceptance criteria

This design stage is complete when:

- the current `dblm.get()` data path and public STRING contract are documented accurately;
- the direct serializer's ownership, input view, output buffer, error, ordering, numeric, escaping, and depth contracts are specified;
- the embedded-NUL compatibility question is explicitly recorded;
- implementation and test boundaries for `get()`, `getPath()`, `find()`, and LMDB pointer lifetime are separated;
- no runtime/API behavior has changed.
