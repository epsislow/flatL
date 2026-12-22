# FGD39-v6 — Structured FGIR lowering

## Scope

FGD39-v6 makes the structured dense FGIR representation an input to the FB-v6
lowering path. The current FB-v6 encoding remains unchanged. Structured operands
are resolved against the owning `FgirDenseUnit`; lowering no longer needs to
re-read the dense source spelling for the migrated instruction families.

## Lowering paths

- `as`: assignment target and value are reconstructed from the structured slot
  and pool/slot references.
- `gu`: both comparison operands and the operator are taken from structured
  fields.
- `na`: native identity, ordered arguments, and optional result binding are
  taken from structured fields. The normal native resolver and native-tag
  validation still run on the lowered FB-v6 expression.
- `fc`: the function definition reference, argument slots, and result slots are
  resolved from the structured operand vector before normal function lowering.
  A dynamic tag expression remains in the existing parsed semantic field; it is
  not reparsed from the original dense instruction text.
- `cb`: the block-id expression and optional result binding are taken directly
  from the structured operands when the FB-v6 call-block payload is emitted.
- `fe` / `fo` and `wh` / `dw`: catalog-backed source/condition and item-slot
  operands are used to form the FB-v6 loop payload. Existing typed block-target
  fields continue to supply control-flow targets.
- `pr` / `pl`: panic reason/location bindings are resolved from structured slot
  operands. `pn` / `px` retain their existing semantic instruction kinds.
- `jp` and `lp`: targets remain in the existing typed FGIR control-flow fields;
  these forms do not introduce a new target catalog in this stage.

The compatibility `FgirInstr.text` field remains present for legacy instructions,
diagnostics, and non-catalog expressions. FB-v6 still receives its established
payload representation, so no FB version or VM change is part of this stage.

## Correctness correction

While validating structured lowering against mixed comma packets, an existing
FGIR population indexing issue was exposed: structured metadata for each packet
segment was written to the first instruction of the physical source line. This
could cause a later `na` segment to overwrite the earlier `as` metadata and could
also omit an earlier assignment from variable-slot discovery. Structured
population now starts at the instruction index for the current segment. Source
line labels continue to attach to the final emitted instruction as before.

## Validation

- `make flc -j2` — passed.
- `make flvm` — passed.
- Built `bin/libflat_math.so` for the math-native cases.
- `bin/run_tests flc_fb_dense -v -o` — 40 passed, 0 failed.
- Compiled representative `as`, `gu`, `na`, `fc`, `cb`, `jp`, loop, panic, and
  mixed-packet cases against both FGD39-v5 and FGD39-v6; their FB-v6 outputs were
  byte-identical.

## Invariants

1. FB v6 remains the emitted format and its payload bytes remain compatible.
2. Dense catalog indices are resolved only through the block's owning
   `dense_unit_index`.
3. Native resolution, optional-native validation, and native tag validation are
   not bypassed by structured lowering.
4. Function argument and result slots come from the structured `fc` operands;
   dynamic tag expressions continue through their existing semantic field.
5. Existing functional tests remain the behavioral oracle. No tests were added
   to assert the exact text or binary spelling of FGIR/FB.
6. No runtime semantics or source syntax changes are included.

## Next

FGD39-v7 removes the remaining dependency on compatibility text for structured
instructions in pre-lowering analysis and validation, and proves that the
structured path remains functional when the legacy text field is unavailable
for those instructions. FB v7 remains out of scope until that work is complete.
