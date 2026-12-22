# FB7-v12 — Audit of Existing FlatL GUARD Semantics

**Base:** complete `flatL-FB7-v11.zip`.
**Scope:** record the existing `guard` contract from the current parser, compiler, VM, documentation, and functional tests before defining any FB7 lowering for it.
**Code changes:** none. This is a semantic contract stage; it does not add a new language construct or change FB6/FB7 output.

## 1. Source-level construct

A guard is an expression check embedded in the sequential instruction stream. It is not a general `if/else` statement and does not imply a pair of ordinary successor blocks.

- A true guard continues with the next instruction in the current block.
- A false guard transfers to its resolved `#or` handler when one exists.
- A false guard without a handler terminates the current VM run with logical `FAIL` (and reports an unmapped guard diagnostic).
- A guard evaluation error is not logical failure: it follows the VM panic path, including the applicable `#panic.any` recovery behavior.

The language documentation describes the construct as `expr == value` and documents the handler block as `#or`.

## 2. Handler resolution

The existing compiler resolves the handler for a guard in this order:

1. Generated instruction-specific label `#or.<owner-block>.<instruction-index>`.
2. If the source guard has a line label, `#or.<owner-block>.<line-label>`.
3. For a guard nested inside an `#or` handler, the short nested alias `#or.<line-label>` is also accepted.

Indented local guard handlers are lowered by the parser to ordinary generated `#or` blocks, using the line label when present or the instruction index otherwise. The compiler stores the resolved target as a bytecode block-entry offset. No call frame is created for this transfer.

## 3. Existing bytecode behavior

The current `OP_GUARD` payload is:

- `u32` handler bytecode offset; zero means no mapped handler;
- NUL-terminated guard expression text.

At runtime:

- `flat_value_eval_guard(...) > 0`: advance by the current instruction size;
- result `0` with a nonzero handler offset: set the instruction pointer directly to the handler offset;
- result `0` with no handler: emit the unmapped-guard diagnostic and finish with `FLAT_TERM_FAIL`;
- result `< 0`: route the reported evaluation error through `vm_jump_panic_any(...)`, or finish with `FLAT_TERM_PANIC` if no panic recovery target is available.

The handler is ordinary FlatL block code. The guard operation itself does not establish an automatic join, merge, or return point after the handler.

## 4. Dense syntax

The dense `gu` segment is only an alternate parser/lowering surface for the same `FGIR_GUARD` operation. Its comparison grammar is:

`gu <left-operand> <comparison> <right-operand>`

Comparisons currently include `==`, `!=`, `<`, `>`, `<=`, and `>=`. Dense operand references use the established slot/pool catalog rules. The parser preserves canonical comparison text for the existing guard compiler and local-handler resolution; the VM semantics remain the same as the non-dense guard.

## 5. Evidence in the current archive

- `src/common/parse.c`: creates `FGIR_GUARD`, handles line labels, and lowers indented local guard handlers to `#or` blocks.
- `src/common/compile.c`: `find_guard_handler()` resolves generated and line-label handlers; the `FGIR_GUARD` lowering emits handler offset plus expression text.
- `src/common/vm.c`: `OP_GUARD` evaluates the expression, continues on true, jumps directly to the handler on false, returns logical `FAIL` if unmapped, and routes evaluation errors through panic recovery.
- `plans/60_FB_DENSE_FL_OPCODE_SECTIONS.md`: FGD15 documents the dense `gu` grammar and states that canonical comparison text is preserved and VM behavior is unchanged.
- `test/cases/flc_fb_dense/029_fb_dense_guard_lt_runtime`: verifies dense numeric `<` guard success and sequential continuation.
- `test/cases/flc_fb_dense/030_fb_dense_guard_fail_runtime`: verifies an unmapped false guard terminates with `FAIL` and does not execute the next instruction.
- `test/cases/flc_fb_dense/022_fb_dense_line_label_or`: verifies dense end-of-line label routing to an `#or` handler.
- `test/cases/guard_sugar/003_or_line_label`: verifies non-dense line-label routing to an `#or` handler.
- `test/cases/values/013_ne_comparison_guard` and `014_ne_comparison_guard_fails`: verify comparison behavior for `!=` through the guard helper surface.

## 6. FB7 representation constraints

Any later FB7 representation must preserve these distinctions explicitly:

- `GUARD` remains a guard-specific operation, not a generic `BRANCH`.
- The expression must retain the existing evaluator's comparison semantics; it must not be reinterpreted as a new boolean-expression language.
- The optional `#or` destination is a resolved block identity/reference, not a call target and not an implied merge point.
- Absence of a handler means logical `FAIL`, not fallthrough.
- Evaluation errors remain separate from false results and must preserve panic routing.
- The true path is ordinary sequential continuation; no explicit synthetic true block is required by existing FlatL semantics.
- `#or` handler bodies remain normal FlatL code and retain their own terminal/transfer behavior.

The current CODE v1/v2 codec has a `GUARD` opcode and `EXPR`/`BLOCK` operand kinds, but its per-opcode operand contract is not yet a compiler/VM integration contract. Do not treat the mere presence of these enum values as proof that the mapping is implemented.

## 7. Explicit non-goals

- No `BRANCH`, `IF/ELSE`, `PHI`, generic CFG terminator, or implicit merge semantics.
- No change to parser, compiler, VM, FB6 output, or existing functional tests.
- No claim that CODE v1/v2 can currently execute a guard.
- No compiler lowering or `flvm` integration in this stage.

## 8. Next implementation prerequisite

Before adding executable FB7 guard lowering, define and test the operand contract for the existing `GUARD` operation using only the semantics above. Then trace the remaining existing control/lifecycle operations (`OK`, `FAIL`, `RETURN`, `JUMP`, `CALL`, loop operations, `NEXT`) from their current FGIR lowering and VM dispatch so the first integrated CODE schema can represent the existing instruction set without inventing control-flow semantics.
