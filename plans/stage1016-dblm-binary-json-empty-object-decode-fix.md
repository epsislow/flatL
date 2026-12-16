# Stage1016 — DBLM Binary JSON Empty-Object Decode Fix

## Problem

After Stage1015, the codec test reaches the root empty-object case `{}` but fails during binary decode. The decoder allocates temporary key/value arrays only when `count > 0`, then passes NULL pointers to `flat_obj_build()` for an empty object. `flat_obj_build()` rejects NULL arrays before its zero-count handling.

## Fix

- Handle `BN_OBJECT` with `count == 0` by calling `flat_obj_empty()` directly and wrapping the resulting collection ID with `flat_value_set_object()`.
- Retain the one-shot `flat_obj_build()` path for non-empty objects.
- Extend case 218 with nested empty objects and arrays, including empty objects inside arrays and nested objects.
- Remove obsolete `216_binary_json_codec`, which duplicated the ID of `216_autocommit_catalog_cache`; retain case 218 as the single codec test.

## Scope

No FLJ1 wire-format, encoder, DBLM persistence, `jsonFormat`, `dblm.set()`/`dblm.get()`, or index-maintenance changes.

## Validation

Run the focused codec test and then the DBLM suite:

```sh
bin/run_tests 'dblm[218]' -v -e -o
bin/run_tests --categ=dblm -v -e -o
```
