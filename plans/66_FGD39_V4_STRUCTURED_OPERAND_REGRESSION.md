# FGD39-v4 — Structured operand observability and regression coverage

## Scope

FGD39-v4 makes the structured Model-B operands observable through `flc --dump-ir`
and adds regression coverage for `as`, `na`, and `gu`, including the legacy
literal fallback. The FB v6 representation, lowering, and runtime semantics are
unchanged.

## Correction discovered while adding the regression

`flat_fb_dense_split_packet()` preserves the leading `&` on each split segment,
but `flat_fb_dense_populate_structured()` expects the op2 token without it.
The packet population wrapper previously passed the marker through unchanged,
so structured population silently remained `FGIR_DENSE_OP_NONE` for packet
instructions. FGD39-v4 strips the packet marker and surrounding whitespace
before calling the structured parser. This makes the FGD39-v2 structured fields
actually populate on the parser path.

## Dump format

`flc --dump-ir` adds one `dense=` diagnostic suffix for structured instructions:

- `dense=AS operands=[slot:N,pool:N|slot:N]`
- `dense=GU operands=[slot:N,pool:N|slot:N] operator=...`
- `dense=NA operands=[native:N,...]` with optional `bind=slot:N`

Instructions that contain raw literal operands retain the original text-only
representation and do not print a partial structured record.

## Regression coverage

`flc_fb_dense#42` checks all three structured opcodes, native argument order,
optional bind, comparison operator preservation, and literal fallback.

## Invariants

1. Structured operands are populated from the same packet segment that produced
the corresponding FGIR instruction.
2. Dense catalog indices remain local to `dense_unit_index`.
3. Literal fallback remains text-only; no partial structured operand record is
emitted.
4. Dump output is diagnostic only and does not change FB v6 bytes or runtime.
