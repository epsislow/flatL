# Stage1028 — FLJ1 direct JSON Pointer reads in DBLM

## Goal

Add a DBLM read operation that traverses a `jsonFormat: 1` FLJ1 record by an
RFC 6901 JSON Pointer without decoding unrelated document branches.

## API

`dblm.getPath(dbOrTransaction, key, jsonPointer)` returns compact JSON text for
the selected value, or `null` when the primary key or path does not exist.
The empty pointer selects the complete document. Object-key escaping follows
RFC 6901 (`~1` for `/` and `~0` for `~`); array indices use canonical decimal
notation. The operation is available only for format-1 handles. Format 0
continues to use `dblm.get()` and its legacy text behavior.

## Implementation

- Add an internal decoder for an already validated `FlatJsonBinaryValue` view.
- Register `dblm.getPath` as a native DBLM function and accept database or
  transaction handles.
- Validate the complete FLJ1 document before pointer traversal.
- Traverse using zero-copy accessors and decode only the selected subtree for
  JSON serialization; never materialize unrelated siblings.
- Return `null` for missing keys/paths and report malformed pointers, invalid
  format use, or corrupted FLJ1 as errors.

## Tests

DBLM case #227 covers nested object and array traversal, scalar values, JSON
Pointer escaping for `/` and `~`, explicit JSON null, empty string, missing
paths, root selection, and a read transaction.

## Compatibility boundaries

- Existing `dblm.get()` and `find()` return shapes are unchanged.
- Format-0 storage and read behavior are unchanged.
- No index catalog, posting encoding, write path, or durability behavior is
  changed.
- The generic FLJ1 accessor API remains DBLM-independent.
