# FGD39-v2 — Structured operands for `as`, `na`, and `gu`

## Scope

FGD39-v2 populates the Model-B structured FGIR fields for dense `as`, `na`,
and `gu` instructions while retaining the expanded `FgirInstr.text` string as
the compatibility representation consumed by the current compiler.

No lowering, runtime, FB v6 serialization, or instruction semantics are changed.

## Representation

- `as`: `dense_op = FGIR_DENSE_OP_AS`; operands are destination slot then source
  pool/slot reference.
- `gu`: `dense_op = FGIR_DENSE_OP_GU`; operands are left slot then right
  pool/slot reference; `dense_operator` stores the comparison token.
- `na`: `dense_op = FGIR_DENSE_OP_NA`; operand zero is the native catalog
  reference, followed by zero or more pool/slot argument references. An
  optional `-> sN` destination is stored in `dense_bind`, with
  `dense_has_bind` set.

All indices remain scoped to the owning block's `dense_unit_index`.

## Compatibility

Raw literal operands that cannot be represented as catalog references remain
valid through the existing text representation. For those instructions the
structured opcode stays `FGIR_DENSE_OP_NONE`, avoiding a partial or misleading
structured description. Existing text parsing and lowering remain authoritative.

## Validation

- `make -B flc -j2` succeeds.
- `bin/flc --check` succeeds for dense assignment, guard, native multi-argument,
  and slot-to-slot assignment fixtures.
- Full `flc_fb_dense` runtime suite was not completed in this environment because
  the `flvm` build did not finish within the available build window; its runner
  failures were caused by the missing `bin/flvm`, not test assertions.
