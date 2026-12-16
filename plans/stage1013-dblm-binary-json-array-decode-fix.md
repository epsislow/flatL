# Stage1013 — DBLM Binary JSON Array Decode Fix

## Problem

The Stage1012 codec test exposed a round-trip failure for mixed arrays. The decoder returned only the nested container elements for a value such as `[null,true,false,0,-1,1.5,"x",[],{}]`, dropping the primitive elements.

## Fix

- Decode each array child into a temporary `FlatValue` array.
- Build the final FlatL list once with `flat_list_build()`, which pins nested collection values while constructing the destination list.
- Preserve the original element order and all JSON value kinds.

## Test registration correction

DBLM case ID 216 was already used by `216_autocommit_catalog_cache`. The codec test is moved to `218_binary_json_codec` with ID 218, and the Makefile target points to the new source path.

## Scope

No change to the FLJ1 binary format, encoder, DBLM persistence, `jsonFormat`, `dblm.set()`/`dblm.get()`, or index maintenance.

## Validation

Run:

```sh
bin/run_tests 'dblm[218]' --categ=dblm -v -e -o
```

The full native codec test build was attempted during preparation but exceeded the available execution window; user-side focused test result is required before proceeding to Stage1014 integration.
