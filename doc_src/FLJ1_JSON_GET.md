# DBLM `get()` JSON text boundary

`dblm.get(db, key)` keeps its established public return type: a STRING containing JSON text, or `null` when the key is absent.

With `jsonFormat: 0`, the stored text is returned unchanged. With `jsonFormat: 1`, the primary DBI contains FLJ1 bytes; the native boundary validates and decodes that record, then serializes the value to compact JSON text. Raw FLJ1 bytes are never exposed by `dblm.get()`. Because the result is serialized from the value model, insignificant whitespace and the original numeric token spelling are not preserved.

The runtime storage API remains byte-oriented. This conversion occurs only at the public `dblm.get()` boundary. Query matching, filtered counting, and deletion continue to operate directly on FLJ1 views; `find()` decodes only records included in its returned page.

A malformed FLJ1 value is reported as `dblm.get.binary_corrupt`; it is not returned as an opaque string.
