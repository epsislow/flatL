# FLJ1 binary JSON accessors

`include/flat_json_binary.h` exposes a generic, read-only API for navigating FLJ1
buffers. It is intentionally independent of DBLM, LMDB, `FlatValue`, and the
FlatL runtime so any native subsystem can use the same representation.

## Buffer and lifetime

`flat_json_binary_open()` validates the complete document, including all nested
node headers, directory entries, key ranges, child ranges, and nesting depth.
It does not allocate memory and does not copy the input. The caller must keep
the original FLJ1 buffer alive and unchanged until all document and value views
have been discarded.

A `FlatJsonBinaryValue` is a non-owning reference consisting of the document,
node offset, and node length. Accessors return pointers into the original
buffer for strings and object keys. Those pointers have the same lifetime as
the input buffer.

`flat_json_binary_close()` clears the document view; it does not free the
input buffer.

## Basic usage

```c
#include "flat_json_binary.h"

FlatJsonBinaryDoc doc;
FlatJsonBinaryValue root, customer, name;
const char *bytes;
size_t length;

if (flat_json_binary_open(&doc, stored_bytes, stored_length) != 0) {
    /* Invalid FLJ1 record. */
}
if (flat_json_binary_root(&doc, &root) == 0 &&
    flat_json_binary_object_get(&root, "customer", 8, &customer) == 0 &&
    flat_json_binary_object_get(&customer, "name", 4, &name) == 0 &&
    flat_json_binary_string(&name, &bytes, &length) == 0) {
    /* bytes/length point directly into stored_bytes. */
}
flat_json_binary_close(&doc);
```

## API groups

- `open`, `close`, and `root` manage the non-owning document view.
- `type`, `bool`, `number_parts`, and `string` read scalar values.
- `object_count`, `object_at`, and `object_get` navigate objects.
- `array_count` and `array_get` navigate arrays.
- `pointer_get` follows an RFC 6901 JSON Pointer. The empty pointer selects
  the supplied value; `/`-separated segments support `~0` and `~1` escaping.
- Object and array iterators walk members in serialized order without
  allocating.

`flat_json_binary_number_parts()` returns the FLJ1 number class, storage tag,
and the exact 64-bit payload bits. The payload is not converted to `double`,
so integer precision and the encoded numeric representation are preserved.

## Return values

- `0`: success.
- `1`: a requested object member or JSON Pointer path does not exist.
- `-1`: invalid arguments, wrong value type, malformed document, or invalid
  iterator state.
- Iterator `next()` returns `1` for an item, `0` at end, and `-1` on error.

## Validation and security

Opening a document performs a complete structural validation pass. This
prevents later accessors from following unchecked offsets in a malformed
buffer. The validator enforces the FLJ1 version, reserved fields, node
payload lengths, container directory sizes, child boundaries, key boundaries,
supported node types, scalar payload sizes, and the maximum nesting depth.

The API is read-only. It does not construct `FlatValue` objects, allocate
collections, or materialize JSON text.

## DBLM integration

Stage1023 introduced the generic accessor layer. Stage1024 uses it for direct
FLJ1 JSON_QUERY evaluation in `dblm.find()`, filtered `dblm.count()`,
`dblm.delWhere()`, and `dblm.explainAnalyze()`. Matching and path traversal
operate on non-owning binary views; only result rows returned by `find()` are
decoded to the existing public `{key, value}` shape.

Stage1025 moved secondary-index value extraction for live writes/deletes,
initial builds, online rebuilds, and integrity checks to the same validated
zero-copy views. Stage1026 avoids redundant primary-value reads and JSON_QUERY
rechecks when exact READY index postings prove the complete predicate.

Stage1029 standardizes DBLM `getPath`, `setPath`, and `delPath` on the public `$` / `.property` / `[index]` JSON path syntax, independent of the stored format. DBLM keeps FLJ1 parsing and encoding internal; path mutations reuse the normal DBLM write path so secondary indexes and unique constraints remain consistent.

## DBLM public value boundary

For `jsonFormat: 1`, `dblm.get()` validates FLJ1, decodes the complete value, and returns compact JSON text to preserve the established public STRING API. It does not expose raw FLJ1 bytes. `dblm.getPath()` keeps FLJ1 subtree traversal on validated zero-copy views and decodes only the selected value. `setPath()` and `delPath()` use the common Flat JSON value model to apply structural mutations, then encode through the regular DBLM write path. Their public behavior is identical across storage formats; the FLJ1 representation remains internal. `find()` decodes only rows that are actually returned; count and delete paths do not materialize returned values.
