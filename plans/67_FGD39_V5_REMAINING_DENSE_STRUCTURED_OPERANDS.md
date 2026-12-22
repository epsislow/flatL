# FGD39-v5 — Remaining dense instruction operands

## Scope

FGD39-v5 extends the structured FGIR metadata from `as` / `na` / `gu` to the
remaining dense operation families already represented by `FgirDenseOp`:

- `fc` — function definition reference, argument slots, and result slots;
- `cb` — block-id operand and optional result binding;
- `jp` — explicit jump operation; its target remains in the existing typed
  `FgirInstr.call_target` field;
- `lp`, `wh`, `dw`, `fe`, `fo` — loop operation and any catalog-backed source /
  condition / item-slot operands; the block target remains in the existing
  `FgirInstr.foreach_block` field;
- `pn`, `px`, `pr`, `pl` — panic operation and optional result slot. The exact
  panic operation remains represented by `FgirInstr.kind`.

The `fc` operand vector is sized for the existing maximum function argument and
result counts: one definition reference, up to `FGIR_MAX_FUNC_PARAMS` argument
slots, and up to `FGIR_MAX_FUNC_RETURNS` result slots. Its order is:

`[DEF, argument slots..., result slots...]`.

For `cb`, `dense_operands[0]` is the pool/slot block-id value when it is a
catalog reference; `dense_bind` represents the optional result slot. Literal or
non-catalog expressions remain on the compatibility text path.

For loops, `wh` / `dw` carry the catalog-backed condition value when available;
`fe` / `fo` carry the catalog-backed source and item slot. `lp` and explicit
control-flow targets do not require a catalog operand. Targets continue to be
preserved in existing FGIR fields rather than introducing a new block-label
catalog in this stage.

## Compatibility

- `FgirInstr.text` remains intact as the compatibility representation.
- Existing FGIR semantic fields (`func_name`, `func_args`, `func_ret`,
  `call_target`, `call_out`, `loop_cond`, `foreach_item`, `foreach_block`, etc.)
  remain populated as before.
- FB v6 bytes, lowering, and VM execution semantics are unchanged.
- No new tests assert the textual or binary representation of FB. The existing
  functional `flc_fb_dense` suite (#1–#40) remains the behavioral baseline.
- The diagnostic `--dump-ir` may display structured metadata, but it is not a
  compatibility contract and is not used as a functional test oracle.

## Out of scope

- Lowering from structured operands (planned for FGD39-v6).
- Removing or changing the compatibility text representation (planned for
  FGD39-v7).
- FB v7 format, emitter, or loader changes.
- Introducing a block-label catalog or changing dense source syntax.

## Validation

Validated in the preparation environment:

- `make flc -j2` — passed.
- `make flvm` — passed.
- Built the native math/list/object/CSV plugin targets required by the dense suite.
- `bin/run_tests flc_fb_dense -v -o` — 40 passed, 0 failed.

The temporary structural-only cases #41/#42 from the earlier iterations are not
part of this functional suite; the suite remains #1–#40 as requested. The
structured fields are inspected only during development, not asserted as a
serialized FB compatibility contract.
