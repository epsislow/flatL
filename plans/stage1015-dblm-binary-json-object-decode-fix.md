# Stage1015 — DBLM Binary JSON Object Decode Fix

## Problem

Stage1014 diagnostics show that case 218 fails during `binary decode` for a deeply nested object. The object decoder built the result incrementally with repeated `flat_obj_set_copy()` calls, unlike the corrected array decoder which constructs the collection in one operation.

## Fix

- Decode object member keys and values into temporary arrays.
- Validate each key and recursively decode each child before constructing the parent.
- Build the completed object once with `flat_obj_build()`, which pins ephemeral nested collection values during construction.
- Preserve member order and the existing FLJ1 record layout.

## Scope

No wire-format, encoder, DBLM persistence, `jsonFormat`, `dblm.set()`/`dblm.get()`, or index-maintenance changes. The Stage1014 diagnostics remain in case 218.

## Validation

Run:

```sh
bin/run_tests 'dblm[218]' -v -e -o
```

Then run the full suite without a category filter if the focused case passes:

```sh
bin/run_tests --categ=dblm -v -e -o
```
