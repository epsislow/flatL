# Stage 1063 — Guard sugar for native-call comparisons

## Status

**Implemented (v1).** `flc` lowers `guard <lhs> <op> <rhs>` to two assigns plus a guard on `__guardL* ` / `__guardR* `. Both-native comparisons without `guard` are a compile error. Tests: suite **`guard_sugar`** (happy path, compile rejects, `#or` on false compare, `#panic` on expanded native assign with unified `panicLoc`); related: `guard_or` (unmapped/#or infra), `mod_guard` (`guard.truly`), `values` (`!=` on guard lines).

## Problem

Today a line such as:

```flat
m.calc("1+23") == m.calc("22+2")
```

is classified as `FGIR_GUARD` and compiles, but `flat_value_eval_guard` does not evaluate native calls on either operand. The comparison tends to fail silently (logical false) rather than comparing results. Users must write:

```flat
left = m.calc("1+23")
right = m.calc("22+2")
left == right
```

That is correct but verbose for a common pattern.

## Goal

Offer **one source line** that lowers to the same FGIR/bytecode effect as two assigns plus a classic guard, without adding a full expression parser or executing natives inside `flat_value_eval_guard`.

## Proposed surface syntax

**v1 (recommended):** explicit keyword on the guard line:

```flat
guard m.calc("1+23") == m.calc("22+2")   #.cmpFail
```

Optional follow-up: auto-detect the same shape without `guard` and either desugar or **compile-error** (never silent false). Until detection exists, require `guard`.

Relational operators: `==`, `!=`, `<`, `>` `<=`, `>=` (same set as guard lines today).

### Operand shapes (v1)

Each side of the operator must be exactly one of:

- a **native call** (same rules as assign/IO RHS: `module.fn(...)`, optional `->` bind not allowed on sugar line);
- an **assign-RHS** value (variable, literal, path, object/list literal, etc.) already supported in guards.

**Not in v1:** arithmetic, nested natives inside larger expressions, `guard.truly("...")` string sugar, `while`/`dowhile` string conditions.

## Desugaring (compile time only)

For one sugar line in block `#B`, the compiler inserts **three instructions** in order (names illustrative; no `#` prefix — `#` remains block/handler namespace only):

```text
__guardL<n> = <left operand eval>    ; FGIR_ASSIGN or FGIR_IO equivalent
__guardR<n> = <right operand eval>
__guardL<n> <op> __guardR<n>         ; FGIR_GUARD (payload uses variable names)
```

- `<n>` is a per-block (or per-unit) serial to avoid collisions with user names; prefer a reserved prefix e.g. `__guardL` / `__guardR` documented as compiler-generated.
- The **user source file** still shows **one line**; temporaries are not authored by the user.
- No `free` of temporaries beyond normal block lifetime.

Equivalent manual program must behave identically aside from variable names and instruction indices.

## Source location and `#or` handlers

User-written `#.<lineLabel>` on the sugar line attaches to the **final guard instruction**, not to the synthetic assigns.

| Mechanism | Behavior |
|-----------|----------|
| `#or.#B.<lineLabel>` | Resolved from label on **guard** instruction (unchanged semantics). |
| `#or.#B.<index>` | **Fragile** when sugar inserts extra instructions; document that numeric `#or` handlers may shift — prefer `#.<label>` on sugar lines. |
| `unmapped guard` / PLIN | Site and expr snippet refer to the **user sugar line** / guard step, not to hidden assigns. |
| FLEditor / disasm | May show three FGIR steps or fold visually; panic/guard sites map to the user line. |

Indented **local `#or` handler** under the sugar line follows the same rules as a normal guard (handler owns logical failure of the comparison only).

## Panics from native calls on sugar lines

**v1 simplification (agreed):** any infrastructure **PANIC** from either synthesized assign shares **one location** — the user's sugar line. The user cannot tell which `m.calc` failed; that is an explicit sugar limitation.

- Register panic sites (PLIN / `panicLoc`) so both native steps report the **sugar anchor**, not distinct synthetic line numbers.
- Handler resolution: existing `#panic.#B.*` / indented infrastructure-panic blocks tied to that anchor (exact binding TBD in implementation: single site id shared by all three emitted instructions).

Sugar does **not** expose per-operand panic handlers in v1.

## Line modifiers `?` and `~`

Same rule as today for plain guards: **reject at compile time** if the sugar line begins with `?` or `~`:

```text
line modifier (? or ~) requires a native call on this line
```

- Neither `?` nor `~` applies to the synthesized assign lines.
- Users who need `?` or `~` on native calls must use the expanded manual form.

## Explicit non-goals (v1)

- `x = m.calc(...) == m.calc(...)` (assign + comparison on one line) — still invalid / guard classification; out of scope unless separately specified.
- Rich expressions in operands (`m.calc("1") + 1 == 2`).
- Dynamic guard strings (`guard.truly(variable)` remains separate).
- Per-operand panic routing or operand-level `?`.

## Implementation outline

1. **Parse (`flc`)**
   - Recognize `guard` prefix (or agreed auto-detect).
   - Validate two operands and one relational operator; reject malformed lines with a clear diagnostic (not silent false).
   - Reject `?` / `~` via existing `line_mod_allowed` path.
   - Lower to three `FgirInstr` records; copy `line_label` and source line metadata to the guard instr; mark assign instrs with shared **sugar site id** for panic/OR tooling.

2. **Compile**
   - Emit assign/IO then `OP_GUARD` as today; `find_guard_handler` uses guard instr only.
   - Panic site emission: map both native emissions to sugar anchor (extend `FlatCompileContext` or FGIR sugar metadata).

3. **VM**
   - No change to `flat_value_eval_guard` operand rules for non-sugar guards.
   - Sugar guard payload only references temporaries filled by prior opcodes in the same block.

4. **Diagnostics**
   - Replace silent false for `native() == native()` without sugar: **compile error** suggesting `guard` or manual split (once enforcement lands).

## Tests (planned)

| Area | Case idea |
|------|-----------|
| Happy path | `guard m.calc("1+2") == m.calc("3")` → OK |
| Relational | `>`, `!=`, etc. |
| `#or` by label | `#.<id>` on sugar line + handler block |
| Panic | left or right `m.calc` invalid → same `panicLoc` / handler; stderr site on sugar line |
| Modifiers | `? guard ...` and `~ guard ...` → `line modifier` error |
| Parity | Expand manual equivalent; compare stdout/exit/termination |
| Regression | Plain `a == b` unchanged; `guard.truly` unchanged |

Suggested suite: `flc` compile tests + `flvm` run tests under `test/cases/guard/` (e.g. `017_guard_native_sugar_*`).

## Documentation

- [SPECIFICATION.md](../doc_src/SPECIFICATION.md) §1.2.3 — syntax, `#or` / `#panic` anchoring, modifier rejection.
- [natives/guard.md](../doc_src/natives/guard.md) — native `guard.*` vs keyword sugar; test suite names.
- [TOOLCHAIN.md](../doc_src/TOOLCHAIN.md) — `run_tests guard_sugar` example.
- Regenerate site docs with `make docs` when publishing (updates `docs/doc_site/js/doc-data.js`).

## Open points (minor)

- Exact spellings: `guard` keyword vs `compare` — **`guard` chosen** in discussion.
- Auto-detect without keyword: follow-up vs v1 requirement.
- WASM/FLEditor: same `flc` lowering; no VM fork.

## References

- Current guard classification: `src/common/parse.c` (`line_is_comparison_guard`, `classify`).
- Guard eval: `src/common/value_ops.c` (`flat_value_eval_guard`).
- `#or` / panic handler resolution: `src/common/compile.c` (`find_guard_handler`, `find_panic_handler`, PLIN).
- Modifier rule: `parse.c` `line_mod_allowed` — native call lines only.