# FGD39-v7 — Text-independent dense analysis

## Scope

FGD39-v7 removes remaining analysis/lowering dependencies on compatibility
`FgirInstr.text` for structured dense instructions while retaining the source
spelling for diagnostics and existing `--dump-ir` output. FB v6 remains the
emitted format. This stage does not change the VM or source syntax.

## Changes

- Added `flat_fb_dense_lower_bindings()`. It resolves variables introduced by
  structured `na` and `cb` result bindings, `fc` result slots, `fe` / `fo` item
  slots, and variable-backed `wh` / `dw` conditions directly from the owning
  dense unit's slot table.
- Both compiler variable-discovery passes now consume these structured
  bindings. They no longer rely on the legacy `call_out`, `foreach_item`, or
  `loop_cond` mirrors for structured dense instructions. Legacy instructions
  continue to use those existing fields.
- Structured `fc` preparation creates a lowering copy with an empty
  compatibility `text` field. The function-call lowering path uses the
  structured function definition, argument slots, result slots, and semantic
  dynamic-tag field. For VM-lowered calls, the original source spelling is
  restored only on the emitted diagnostic FGIR instruction, preserving
  `--dump-ir` visibility without making it an input to lowering.

## Validation

- `make flc -j2` — passed.
- `make bin/libflat_math.so` — passed.
- All 40 `flc_fb_dense` cases completed their compiler phase with the expected
  success/failure status.
- The 38 cases whose current `case.toml` assertions match the observed output
  passed end-to-end using the unchanged FB-v6 VM. Two existing `--dump-ir`
  cases (#17 and #19) have stale `stdout_contains` expectations; their current
  output already differs when run with the FGD39-v6 baseline compiler as well.
  No tests were edited to hide or redefine those expectations.
- `make flvm` did not complete in this build environment within the available
  execution window. Runtime checks used the existing FGD39-v6 VM binary; the
  VM/FB format is unchanged by this stage.

## Invariants

1. FB v6 remains the emitted format; no VM or bytecode changes are included.
2. Structured catalog references are resolved only through the block's owning
   `dense_unit_index`.
3. Structured variable discovery does not depend on compatibility text or
   parser-populated mirror fields.
4. Original instruction text remains available for diagnostics and IR dumps;
   it is not consumed by structured FC lowering.
5. Existing functional tests remain unchanged. No new tests assert exact FGIR
   representation or FB byte spelling.

## Next

FGD39-v8 should finish the text-independence audit for any remaining dense
control-flow or native-validation edge cases. Only after that audit is complete
should the FB-v7 format transition begin.
