# Native documentation semantic audit — Batch 3

## Scope

Audited `date`, `clock`, `str`, `list`, `obj`, and `math` documentation against the native handlers, shared date/collection implementations, registry signatures, and existing suite tests.

## Documentation changes

- `date.md`: clarified `parse_auto` input families, seconds/milliseconds threshold, fractional truncation, modifier units, calendar month/year clamping, strict parser behavior, format token behavior, run-offset scope, normalization, and comparison of explicit-offset instants. Added worked examples.
- `clock.md`: documented per-function behavior, stopwatch ID/lifecycle validation, no-op start/stop semantics, lap interval versus cumulative values, `lapClear` baseline behavior, and resource limits. Added pause/resume example.
- `str.md`: documented byte-based indexing/search/length, runtime whitespace trimming, ASCII-only case conversion, literal split semantics and empty fields, strict STRING-only join, non-overlapping replacement, and numeric formatting rules. Added byte-oriented example.
- `list.md`: clarified integer-index conversion (fractional indexes truncate toward zero), valid bounds, half-open slice, splice-as-removal, range whole-number/step/direction behavior, shallow repeated values, shape-query semantics, and `values_to` modes. Removed mixed-language descriptions.
- `obj.md`: documented nested OBJECT creation, non-OBJECT intermediate behavior, `has`/`get`/`remove` differences, insertion-order behavior, and path grammar limits. Added nested COW example.
- `math.md`: clarified scalar domain checks and modulo sign behavior, numeric descriptor homogeneity for list aggregations, optional result tags on `sum2`/`min2`/`max2`, and RNG integer/float interval behavior and default `u32` result.

## Validation

- `bin/run_tests date clock str list obj math -v -e`: 161/161 passed.
- `make -j2`: PASS (`done: all`).
- `make docs`: PASS (`docs/doc_site`, 85 sections).

No runtime implementation or public native API was changed.
