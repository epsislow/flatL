# Stage1017 — DBLM Binary JSON Object Value Binding Fix

## Failure observed

After Stage1016, codec case 218 decodes the deeply nested document but its round-trip comparison shows the first item (`product: "A"`) changed to the second item's value (`product: "B"`). This is consistent with nested collection slots copied into an object without being bound as destination-owned values.

## Root cause

`flat_obj_build()` copied each `FlatValue` into `ob->entries[i].val`, but called `elem_bind()` on the temporary input `vals[i]` instead of the value stored in the destination object. Consequently the destination's nested list/object references were not registered as live bindings. Subsequent collection allocations could reap/reuse those slots, corrupting earlier siblings.

## Fix

Bind `&ob->entries[i].val` immediately after copying the value. Continue to pin the ephemeral input before object construction and unpin it after the destination binding is established. This corrects the shared object-construction helper, rather than adding a codec-specific workaround.

## Scope

No FLJ1 wire-format, encoder/decoder layout, DBLM persistence, `jsonFormat`, `dblm.set()`/`dblm.get()`, or index-maintenance changes. The existing nested round-trip case 218 is the regression test.

## Validation

```sh
bin/run_tests 'dblm[218]' -v -e -o
bin/run_tests --categ=dblm -v -e -o
```
