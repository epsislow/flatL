# FGIR — inventory of the 23 instruction kinds

Status: FGD10 design baseline. This document inventories the `FgirInstrKind` enum in `include/fgir.h` and is the reference list for the direct mini FB dense parser work.

## Product decision

Mini FB dense source (`&` segments and `@fb:*` catalogs) will be parsed directly into `FgirInstr`. Direct FGIR construction becomes the default implementation; it is not gated by a public compiler option. The emitted bytecode remains T0 during this phase. The existing text-expansion implementation may remain temporarily as a test/debug oracle, but it is not the normal compilation path once direct lowering is complete.

No syntax or runtime behavior change is intended. Ordinary FlatL source remains on its existing parser path. Dense and equivalent ordinary FlatL source must produce equivalent FGIR behavior and T0 output.

## Complete opcode inventory

The enum currently contains exactly 23 instruction kinds, in this order:

| # | `FgirInstrKind` | Group | Existing structural fields / current text dependency |
|---:|---|---|---|
| 1 | `FGIR_OK` | terminal | `kind`; no operands |
| 2 | `FGIR_FAIL` | terminal | `kind`; no operands |
| 3 | `FGIR_RETURN` | terminal/control | `kind`; return expression currently remains in `text` |
| 4 | `FGIR_NEXT` | terminal/control | `kind`; no operands |
| 5 | `FGIR_ASSIGN` | value | RHS/LHS currently parsed from `text` by compiler; dense catalog has slot/pool refs |
| 6 | `FGIR_GUARD` | control | condition and guard details currently in `text` |
| 7 | `FGIR_CALL` | control | `call_target`, `call_out`; additional call syntax may remain in `text` |
| 8 | `FGIR_CALL_BLOCK` | control | `call_target`, `call_out`; additional call syntax may remain in `text` |
| 9 | `FGIR_FOREACH` | loop | `foreach_item`, `foreach_block`; source/range details may remain in `text` |
| 10 | `FGIR_FOR` | loop | `foreach_item`, `for_limit`; remaining loop details may remain in `text` |
| 11 | `FGIR_WHILE` | loop | `loop_cond`, `loop_cond_is_var`; condition may remain in `text` |
| 12 | `FGIR_DOWHILE` | loop | `loop_cond`, `loop_cond_is_var`; condition may remain in `text` |
| 13 | `FGIR_LOOP` | loop | loop details currently remain in `text` |
| 14 | `FGIR_RAISE_PANIC` | panic | panic expression/details currently remain in `text` |
| 15 | `FGIR_IO` | native | `call_out`; native call and arguments currently remain in `text` |
| 16 | `FGIR_FREE` | lifecycle | variable currently extracted from `text` |
| 17 | `FGIR_FREEZE` | lifecycle | variable currently extracted from `text` |
| 18 | `FGIR_PANIC_RESET` | panic | reset details currently parsed from `text` |
| 19 | `FGIR_PANIC_REASON` | panic | bind variable currently extracted from `text` |
| 20 | `FGIR_PANIC_LOC` | panic | bind variable currently extracted from `text` |
| 21 | `FGIR_JUMP` | control | jump target currently remains in `text` |
| 22 | `FGIR_FUNC_CALL` | function | function name/args/returns and tag fields are represented in dedicated fields; parser/compiler paths must be audited before direct construction |
| 23 | `FGIR_FUNC_CALL_VM` | function | same function metadata family; `call_via_vm` distinguishes VM dispatch at function definition level |

This is the complete current `FgirInstrKind` inventory. It is not the T0 opcode enum; T0 has its own mapping and must remain unchanged in FGD10.

## Direct-lowering rules

1. A dense segment must produce the same `FgirInstrKind` and semantic fields as the equivalent ordinary FlatL instruction.
2. Do not invent dense forms for instructions whose grammar is not specified. First document the operand grammar and field mapping for each kind.
3. Keep `text` available for diagnostics and for instruction forms not yet structurally represented. Direct parsing must not require generating a replacement FlatL source line and reparsing it.
4. A comma-separated dense source line may append multiple `FgirInstr` entries in source order.
5. Catalog references (`pN`, `nN`, `sN`) must be bounds-checked at parse time. Native references resolve to the existing native call representation; slot references resolve to the declared variable names until a later bytecode format introduces typed slot payloads.
6. T0 emission and VM behavior are out of scope for the initial direct-FGIR transition.

## FGD10 scope

FGD10 establishes this inventory and the direct-lowering contract. Implementation proceeds in later FGD stages by coherent opcode groups, with equivalence tests against ordinary FlatL source. The direct parser must not be switched on for an opcode group until its syntax, field mapping, compiler consumption, and regression tests are covered.
