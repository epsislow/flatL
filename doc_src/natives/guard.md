# Native module `guard`

Core module — no `use native` declaration required.

> **Not the `guard` keyword:** A source line starting with **`guard m.calc(...) == …`** is **compile-time sugar** for two assigns plus a guard (see [SPECIFICATION.md §1.2.3](../SPECIFICATION.md#123-guard-comparison-sugar-guard-keyword)). It does **not** call `guard.truly` at runtime. Tests: suite **`guard_sugar`**. Unmapped / `#or` routing for ordinary guard lines: suite **`guard_or`**.

Evaluates a **guard comparison expression** (same syntax as a guard line: `==`, `<`, `<=`, `>`, `>=`, dotted paths on the left) against the **current VM variable slots** and returns a **BOOL**. This does **not** branch to `#or`; it only produces a value.

## API

| Function | Signature | Result |
|----------|-----------|--------|
| `guard.truly` | `guard.truly(expression)` | `true` when the expression would pass as a guard, else `false` |
| `guard.falsely` | `guard.falsely(expression)` | `false` when the expression would pass, else `true` |

The argument must be a **STRING value** at call time: a string literal or a variable (or other assign-RHS expression such as a path) that already holds the guard text. It must **not** be a nested native call on the same line — build the text on prior lines (e.g. with `str.concat`), pass the variable, or use **`guard`** sugar when both sides are native calls (§1.2.3). The string is then interpreted as **guard comparison text** (same rules as a `==` / `<` guard line).

```text
guard.truly("status == 'ready'") -> isReady
guard.truly('status == "ready"') -> isReady
isReady = guard.truly(condition)
```

Dynamic condition (build the guard text at runtime):

```text
code = '127'
condition = 'code == '
condition = str.concat(condition, '"127"')
guard.truly(condition) -> isMatch
io.outln(isMatch)
```

Use the quoting style that keeps the inner string literal readable (`"` outside when the guard uses `'…'`). The built text must be a **valid guard expression** (e.g. compare `code` to a string literal by concatenating `'"127"'`, not bare `127`, when `code` holds a string).

## Panic reasons

| Reason | When |
|--------|------|
| `guard.eval.type` | Argument is not a STRING |
| `guard.eval.expr` | Empty expression string |
| `type.compare.incompatible` | Typed scalar comparison mismatch (same as guard lines) |
| `memory.alloc` | Out of memory building slot-type scratch |

Malformed expressions with no comparison operator evaluate to **`false`** (`truly`) / **`true`** (`falsely`), matching a guard that does not match.

## Notes

- Comparison rules and structural equality for LIST/OBJECT match [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) guard behavior.
- `?` / `~` line modifiers do not apply; only the expression text is evaluated.
- **`while` / `dowhile`** use the same guard-text interpreter at loop entry and at each `next` (see [SPECIFICATION.md](../SPECIFICATION.md) §1.4.4–1.4.5); they do **not** call `guard.truly` as a native at runtime.