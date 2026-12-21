# FGD26 — function-call pipeline (design reference)

## Purpose

Document how FlatL function calls become FGIR and bytecode, and why
`FGIR_FUNC_CALL_VM` is not a separate FB Dense source opcode. This file
satisfies the reference cited from FGD26 in
`plans/60_FB_DENSE_FL_OPCODE_SECTIONS.md`. Documentation only; no grammar or
behavior specification beyond what the toolchain already does.

## Source-level forms

| Origin | Typical surface | Initial FGIR kind |
|--------|-----------------|-------------------|
| Ordinary FlatL | `fn(a, b) -> r` or `r = fn(a)` | `FGIR_FUNC_CALL` (after `flat_func_try_classify_call` on parse) |
| FB Dense | `&fc dN … -> sN` (+ optional `; tag`) | `FGIR_FUNC_CALL` with `func_name`, `func_args`, `func_rets[]` populated directly (FGD27–FGD28) |
| Disguised call | assign/IO line that parses as call | same classify path on `ins->text` |

There is **no** planned dense op2 for VM dispatch. Call mode is not an author-time
opcode; it is derived from function metadata and linker lowering.

## Post-parse pipeline (link / lower)

```text
parse → FGIR_FUNC_CALL (call sites + metadata)
      → flat_func_resolve_call_sites()  (overload, tags, func_resolved_index)
      → flat_func_lower_program()
            if call_site_uses_vm(caller, callee):
               replace site with temp ASSIGNs + FGIR_FUNC_CALL_VM
            else:
               desugar to VCX ASSIGN/CALL sequence (still text-driven FGIR)
      → flat_compile_fgir (OP func VM or desugared natives)
```

`call_site_uses_vm` is true when the callee and/or caller has `func:callVM 1`
from definition metadata.

## FGIR_FUNC_CALL_VM semantics

- **Not** emitted by the FB Dense parser or by `classify()` on a flatL line.
- Produced only in **`flat_func_lower_program`** for VM-backed functions.
- Carries the same logical call as `FGIR_FUNC_CALL` (`func_name`, `func_args`,
  return bindings, tag flags) but selects the VM opcode emitter in `compile.c`.
- Lowering may still consult `call->text` when argument lists in struct fields
  are incomplete (problem for dense `fc` if `text` stays a compact segment).
  Closing that gap is part of **v1b** (IR + lower + compile without text fallback).

## FB Dense `fc` (FGD27+)

- `@fb:defs` maps `dN` to function names.
- Arguments and results use `@fb:slots` (`sN` → variable names in IR).
- Optional tag after `;` is stored for post-link resolution; dynamic slot tags
  are resolved to variable names at parse time (FGD28).
- Linking and lowering are unchanged from text calls: overload/tag resolution
  and VM vs desugar happen after parse.

## Open work (tracked in plan 60, not in this doc)

1. **v1b compile fast path** for `FGIR_FUNC_CALL` / `FGIR_FUNC_CALL_VM`.
2. **VM lower** must not depend on re-parsing compact dense `ins->text`.
3. **Equivalence tests** text `call` vs `&fc` for the same `.fb`/run.

## Explicit non-goals

- New source opcode for VM calls in `&` packets.
- Changing VM dispatch rules or `func:callVM` meaning.
- T1 payload layout (v2).