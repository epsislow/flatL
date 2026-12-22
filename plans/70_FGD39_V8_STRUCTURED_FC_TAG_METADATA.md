# FGD39-v8 — Structured FC tag metadata

## Scope

Finish the dense function-call (`fc`) independence audit by keeping argument
slots and optional tag expressions in their dedicated semantic fields. The
FB-v6 encoding and source syntax remain unchanged.

## Changes

- Dense `fc` parsing now populates `func_call_has_tag_section` and
  `func_call_tag_expr` directly when a tag section is present. A bare dense
  slot in the tag expression is resolved to its source variable name as before.
- Dense FC call-site resolution uses `dense_arg_count` for overload arity and
  the dedicated tag fields for tagged-overload resolution. It does not split
  `func_args` to recover either piece of information.
- `flat_fb_dense_lower_fc_operands()` reconstructs only the argument list and
  result bindings from the owning dense unit's structured references. It no
  longer appends a tag expression to the argument list; tag metadata remains
  separate and is emitted through the existing FB-v6 function-call payload.
- Legacy non-dense function calls continue through the existing
  `split_call_args_tag()` path.
- No functional tests were changed or added.

## Validation

- `make flc -j2` — passed.
- `make flvm` — passed.
- `make fbdump` — passed.
- `bin/run_tests flc_fb_dense -v -o` — 40/40 passed, including tagged overloads
  and dynamic tag slots (#20).
- `bin/run_tests flc -v -o` — 33/33 passed.
- The broader `func` suite completed 32/38. The six failures concern
  non-dense LIST/OBJECT parameter behavior (#32–#37). I extracted a clean v7
  baseline, built its math plugin, and reproduced the same six failures there;
  they are not regressions from v8.
- The default suite was attempted but did not complete within the available
  window and showed unrelated environment-dependent CSV/DBLM/date failures.

## Invariants

1. FB v6 remains the emitted format; no VM or bytecode changes are included.
2. Dense FC argument and result names are sourced from the owning unit's
   structured operand references.
3. Dense FC overload arity comes from `dense_arg_count`.
4. Dense FC tag presence and expression come from dedicated semantic fields,
   not from `FgirInstr.text` or `func_args` parsing during call-site resolution.
5. Existing functional tests remain unchanged; no assertions about internal
   FGIR representation or exact FB bytes are introduced.

## Next

FGD39-v8 completes the current dense-FGIR text-independence work. The next
stage should be a separate FB-v7 design/transition stage, beginning with an
explicit format compatibility plan and unchanged functional regression suite.
