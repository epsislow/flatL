# Stage 1063 — Guard sugar for native-call comparisons

## Status

**Implemented.** `flc` auto-desugars comparison guard lines when **either** operand is a native call: 0–2 assigns to `__guardL*` / `__guardR*` plus one final guard. Tests: **`guard_sugar`** `#1`–`#7` (four operand shapes, `#or`, `#panic`, modifiers); related: `guard_or`, `mod_guard`, `values`.

## Problem

A line such as:

```flat
m.calc("1+23") == m.calc("22+2")
```

was classified as `FGIR_GUARD` but `flat_value_eval_guard` did not evaluate native calls on either operand (silent logical false). Users had to expand manually:

```flat
left = m.calc("1+23")
right = m.calc("22+2")
left == right
```

## Goal

One source line lowers to the same FGIR/bytecode as assigns plus a classic guard, without a VM expression parser.

## Surface syntax

```flat
m.calc("1+23") == m.calc("22+2")   #.cmpFail
```

| Shape | Desugar |
|-------|---------|
| `3 == 3` | single guard |
| `3 == m.calc("3")` | one assign (right) + guard |
| `m.calc("1+2") == 3` | one assign (left) + guard |
| `m.calc(...) == m.calc(...)` | two assigns + guard |

Relational operators: `==`, `!=`, `<`, `>`, `<=`, `>=`.

Each operand: one native call and/or one assign-RHS value; no `->` on the comparison line.

## Desugaring

```text
__guardL<n> = <left native>          ; only if left is a native call
__guardR<n> = <right native>         ; only if right is a native call
<leftRef> <op> <rightRef>            ; FGIR_GUARD
```

`#.<lineLabel>` on the user line attaches to the **final** guard. Numeric `#or` indices may shift when sugar inserts instructions — prefer line labels.

Panics from native calls on the synthesized assigns share the **user line** site (cannot distinguish left vs right).

`?` / `~` on the comparison line: compile error (same as plain guards).

## Documentation

- [SPECIFICATION.md](../doc_src/SPECIFICATION.md) §1.2.3
- [natives/guard.md](../doc_src/natives/guard.md)
- [TOOLCHAIN.md](../doc_src/TOOLCHAIN.md) — `run_tests guard_sugar`

## References

- `src/common/parse.c` — `guard_expr_needs_native_operand_sugar`, `emit_guard_native_operand_sugar`
- `src/common/compile.c` — `sugar_panic_share_index` / panic site anchor
- `test/cases/guard_sugar/`