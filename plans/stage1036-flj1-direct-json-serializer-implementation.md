# Stage1036 – FLJ1 Direct JSON Serializer Implementation

## Scope

Implement the internal FLJ1-view-to-JSON-text serializer designed in Stage1035. This stage does not change `dblm.get()`, `dblm.getPath()`, `dblm.find()`, public FlatL APIs, or LMDB pointer lifetimes.

## Implementation

- Added `flat_dblm_bjson_stringify_view()` to the internal DBLM binary JSON codec interface.
- The serializer accepts a validated root or nested `FlatJsonBinaryValue` view.
- It writes compact JSON text into a caller-owned buffer and reports the exact byte length excluding the final terminator.
- It does not construct a `FlatValue` tree, allocate per node, retain the input view, or depend on LMDB.
- Object keys are emitted in the same bytewise order as `strcmp()` / the existing `flat_json_stringify()` sorted-key behavior. Ordering uses bounded repeated selection rather than a large recursive per-object stack allocation.
- Number output uses a temporary scalar `FlatValue`, `flat_number_as_f64()`, and `flat_snprintf("%.17g", ...)`, matching the existing buffered stringify path.
- String escaping intentionally matches the current buffered stringify path: quote, backslash, LF, CR, and TAB are escaped; other bytes, including embedded NUL, are copied unchanged.
- Buffer capacity includes the final NUL terminator. The output buffer must not overlap the source FLJ1 document. On failure, the reported output length is zero and partial output must be discarded.

## Tests

Added C test `test/cases/dblm/239_binary_json_direct_serializer/binary_json_direct_serializer_test.c` and Make target `test-dblm-bjson-serializer`.

The test compares direct output byte-for-byte against `flat_json_stringify()` of the decoded equivalent value. Coverage includes scalar values, integer and floating-point values, F32, strings and escapes, UTF-8 keys, object key sorting including prefix-related keys, arrays, nested structures, nested subtree views, undersized output buffers, and embedded NUL byte-length behavior.

## Validation

- Clang `-Wall -Wextra -Werror` syntax check: passed.
- Native Clang build of the new standalone test target: passed.
- Test executable output: `dblm-binary-json-direct-serializer-ok`.
- No runtime/API behavior changed; integration remains a later stage.
