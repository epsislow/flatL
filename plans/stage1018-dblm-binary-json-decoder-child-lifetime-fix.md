# Stage1018 — DBLM Binary JSON Decoder Child Lifetime Fix

## Problem

Stage1017 corrected destination binding in `flat_obj_build()`, but case 218 still showed the first nested product value (`A`) being replaced by the later sibling (`B`). The decoder recursively creates each child before assembling its parent. During that interval, a decoded child collection has no owning parent binding and can be reclaimed/reused when decoding a later sibling. The same lifetime gap exists for decoded string references.

## Change

In both `BN_OBJECT` and `BN_ARRAY` decoding, retain each successfully decoded child immediately, before decoding the next sibling. Keep a count of retained children and release those temporary retains on every success/error exit after the parent builder has had a chance to establish its own ownership. Use `flat_value_retain()`/`flat_value_release()` so both collection references and string-pool references are covered.

The FLJ1 wire format, public DBLM API, and storage integration remain unchanged.

## Validation

Run `bin/run_tests 'dblm[218]' -v -e -o`, followed by the full DBLM category. Runtime validation is pending.
