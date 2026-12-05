# Native documentation semantic audit — Batch 4

## Scope

Audited the specialized numeric modules `math.trig`, `math.stats`, and
`math.mdim` against `src/lib/mod_math_trig.c`, `src/lib/mod_math_stats.c`,
`src/lib/mod_math_mdim.c`, the native registry, shared shape/type definitions,
and the focused native / multidimensional math regression suites.

## Documentation changes

- `math.trig.md`: corrected the canonical-name versus `with trig` alias
  contract to match the per-file native declaration rules; documented exact
  NUMBER/nullary argument requirements, radians/degrees conversion, absence
  of angle normalization, and libm/non-finite behavior. Added a runnable
  angle-conversion example.
- `math.stats.md`: documented the direct non-empty numeric-list contract,
  1024-element bound, non-mutating median sort, sequential mean, exact
  variance/stdev divisor semantics, and non-finite numeric caveat. Added a
  population/sample example demonstrating the explicit divisor.
- `math_mdim.md`: documented rank limit 4, list-only operands, rectangular
  numeric leaves, exact trailing-axis broadcast rules, no scalar-number
  operands, input immutability, flattening reductions, dot/matmul/reshape
  contracts, matrix order limit 64, and the partial-pivot tolerance used by
  determinant/inverse. Expanded role/type tag semantics and the error table;
  added a runnable broadcasting/matrix multiplication example.
- Added `examples/math_trig_angles.fl`, `examples/math_stats_summary.fl`, and
  `examples/math_mdim_broadcast.fl`.

## Validation

- `bin/run_tests native math_mdim -v -e`: 73/73 passed.
- `bin/flatl crun` executed all three new examples successfully; outputs
  matched the documented results (trig floating-point approximations,
  statistics values, and matrix result sum 134).
- `make -j2`: PASS.
- `make docs`: PASS (85 sections).

No runtime implementation or public native API was changed.
