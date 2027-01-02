# Native module `math_gpu`

GPU-accelerated **numeric expression** evaluation over **typed one-dimensional lists** (Vulkan compute). Returns one **scalar** (`calc`) or one **element-wise list** (`calc_list`). **Optional** and **native-only** (not linked in the Emscripten / FlEditor WASM build).

**Design reference:** [MATH_GPU_PLAN.md](../../plans/MATH_GPU_PLAN.md) (§15 aggregates, §15.9 `filter`).

Declare before use:

```text
use native math_gpu with mg
```

**Build:** `make rebuild math_gpu=1` (requires Vulkan headers and loader; see [TOOLCHAIN.md](../TOOLCHAIN.md#optional-modules-http0-dom_compile0)). When disabled (`math_gpu=0`, default), `use native math_gpu` is rejected at compile time.

**Availability:** native ✅ with `math_gpu=1` and a usable Vulkan compute device · WASM ❌

| Call | Returns |
|------|---------|
| `calc(expr)` | **NUMBER** — one scalar |
| `calc_list(expr)` | **LIST** of **NUMBER** — one value per index |
| `calc_list(expr ; lossy)` | same, with lossy integer→`f64` promotion where supported |

Variables in `expr` are resolved from the **current FlatL execution context** (same model as `math.calc()`): no separate variables map argument. Object paths in expressions follow normal FlatL path rules.

---

## `calc_list` vs `calc`

| API | Use when |
|-----|----------|
| **`calc_list`** | You need **one result per list element** (vectorized arithmetic, comparisons, unary ops). Root expression must **not** be an aggregate call (`sum`, …). |
| **`calc`** | You need **one scalar** from **explicit reductions** (`sum`, `min`, `max`, `avg`, `count`) and/or arithmetic on those scalars. Root must evaluate to a scalar (typically an aggregate expression). |

**Domain length:** at least one **list** variable in the expression defines length **N**; all lists in the same expression must have length **N**. **Scalars** broadcast over **N**.

**Empty domain:** `calc_list` on an empty list domain returns an **empty list**. `sum` / `count` over an empty reduction domain return **0**; `min` / `max` / `avg` over an empty domain report **`math_gpu.calc.range`**.

There is **no CPU numeric fallback** when the GPU path cannot run; unsupported expressions or missing device capabilities report **`math_gpu.calc.gpu_unsupported`** (or the typed panics below).

---

## Expression language (shared)

Supported in both APIs (unless noted):

- Literals, identifiers, object paths (where the resolved value is numeric).
- Parentheses, unary `+` / `-`.
- Arithmetic: `+`, `-`, `*`, `/`, `%`, `%%` (`%%` = floor modulo where implemented for integer types).
- Comparisons: `<`, `<=`, `>`, `>=`, `==`, `!=` (numeric / Boolean leaves; comparison results are numeric 0/1 in the list pipeline).
- **Typed lists** only: variables must be declared as **rank-1** numeric lists (or Boolean lists where comparisons allow). Untyped / dynamic lists are rejected with **`type.calc.type`** or **`math_gpu.calc.type`**.

**Declared types matter:** the evaluator uses slot types from the program (`f32[]`, `s32[]`, …), not ad-hoc runtime tagging.

---

## Typed lists and strict contracts

`math_gpu` is built for **declared, rank-1 numeric lists** (and Boolean lists where comparisons allow them). The host validates structure and types **before** any GPU dispatch; it does not scan list elements on the CPU for typing.

| Requirement | Behavior if violated |
|-------------|----------------------|
| Variable declared `name:kind[]` with `kind` numeric (or `b[]` for Boolean lists in comparisons) | **`type.calc.type`** when the list is used in an expression |
| Untyped / `dynamic` list variables | Rejected — use explicit slot types |
| Two lists in the **same** element-wise expression (or inside **one** reduction / `filter` argument) | **Equal length** or **`math_gpu.calc.type`** |
| Scalar variable or literal in a list expression | **Broadcast** — same value at every index |
| Object path in an expression | Resolved at evaluation time; leaf must be numeric (or list only where the expression does not use it as a scalar) |

**Literals:** use suffixes when you care about storage (`1:f32`, `2:s32`, `3:u32`). Unsuffixed whole-number literals may be **contextually narrowed** to a typed integer operand (for example `s32_list + 2` treats `2` as `s32` when the conversion is exact). Out-of-range constants are rejected rather than truncated.

**Example — typed lists and broadcast:**

```text
use native math_gpu with mg

#main
  xs:f32[] = [1:f32, 2:f32, 3:f32]
  offset:f32 = 0.5:f32
  row = mg.calc_list('xs - offset')
  total = mg.calc('sum(row)')
  OK
```

`row` has length **3**; `offset` is not a list but is broadcast in `calc_list`. `total` is one scalar from `calc()`.

---

## Type promotion and mixed operands (`calc_list`)

Element-wise expressions resolve a **single result type per subexpression** on the host, then the GPU runs one typed kernel (32-bit integer, 64-bit integer, or float path). Rules below are what the implementation follows; edge cases are covered by `test/cases/math_gpu` cases in the `#016`–`#050` and integer-mixed families.

### Same-width integers

Operands with the same signed width (`s32` + `s32`, `u16` + `u16`, …) stay on that integer type. Overflow, division by zero, and invalid `%` / `%%` are detected on the **GPU** (`math_gpu.calc.range` / `math_gpu.calc.divzero`).

### Mixed signed and unsigned (same width)

Pairs such as `s32` + `u32` or `s16` + `u16` use **mathematically correct** widening rules implemented on the GPU (often an exact `s64`/`u64` lane for multiply, or documented mixed-modulo behavior). Do not assume C-style silent truncation.

### Integers and floats

| Situation | Typical result |
|-----------|----------------|
| `f32[]` with `f32` scalar or `f32[]` | **`f32`** list |
| `f64[]` or mixing that forces `f64` | **`f64`** list (needs **`shaderFloat64`** on device) |
| Integer list + float literal without exact integer-only path | Often **`f64`** promotion on the element-wise path |
| Integer list + **integer** literal (unsuffixed, exact) | Stays on integer type when narrowing applies |

### Wide integers (`s64[]`, `u64[]`)

Element-wise `s64`/`u64` nested arithmetic uses a dedicated **64-bit** GPU shader when the IR requires it (`shaderInt64`). Values are not routed through `double`.

### Strict vs lossy promotion to `f64`

Default **`calc_list(expr)`** rejects some **lossy** promotions (for example strict `s64[]`/`u64[]` mixed into an `f64` expression) with **`math_gpu.calc.type`**.

```text
mg.calc_list('s64_list + 1.0'; lossy)
```

The **`lossy`** call tag opts into promotion that may lose integer precision. There is no `lossy` tag on **`calc()`** in the same form; capability gaps for `f64` surface as **`math_gpu.calc.gpu_unsupported`** when `shaderFloat64` is missing.

### Comparisons

Comparison operators produce **numeric 0/1** per element (Boolean leaves are also encoded as 0/1). You may add or multiply comparison results like other numeric lists (`(a > b) + (c < d)`). Mixed-type comparisons follow the same promotion rules as arithmetic where applicable.

### Unsupported in GPU strings

- **`^` (power)** — not part of the `math_gpu` whitelist (unlike `math.calc`). Use `math.pow` on scalars outside the string if needed.
- **Nested aggregate calls** such as `sum(min(a, b))` inside one reduction argument — rejected (**`math_gpu.calc.type`** / unsupported IR).
- **Logical AND/OR** — not in the expression language; use comparisons and arithmetic on 0/1 masks, or `filter`.

---

## Reduction rules (`sum`, `min`, `max`, `avg`, `count`)

These functions appear **only** in **`calc()`** strings (not as `calc_list` roots). Evaluation has **two phases**:

1. **Element-wise:** the argument `expr` is evaluated like a `calc_list` over its list domain (length **N**), including scalar broadcast inside that argument.
2. **Reduce:** `sum` / `min` / `max` collapse that length-**N** vector to **one** scalar on the GPU (except `count`, which only needs the length; see below).

### Per-function semantics

| Function | Result | Empty domain (**N = 0**) | Notes |
|----------|--------|---------------------------|--------|
| **`sum(expr)`** | Sum of all elements | **`0`** (typed like the argument) | `f32`/`f64` parallel sum order may differ slightly from sequential CPU |
| **`min(expr)`** | Minimum element | **`math_gpu.calc.range`** | |
| **`max(expr)`** | Maximum element | **`math_gpu.calc.range`** | |
| **`avg(expr)`** | Mean of elements | **`math_gpu.calc.range`** | GPU **`sum`**, then **divide by N on the host** (exact integer division for integer types) |
| **`count(expr)`** | **`N`** — length of the argument’s list domain | **`0`** | **Not** “count nonzeros”; compares / filters inside `expr` do not change `count` unless they change which lists exist — see `filter` |

**`count` examples:**

```text
values:s32[] = [0, 5, -1]
mg.calc('count(values)')            -- N = 3, even if some elements are 0
mg.calc('count(values * 0)')        -- still N = 3 (every index is evaluated)
```

### One reduction argument vs whole expression

| Scope | List length rule |
|-------|------------------|
| **Inside one** `sum(…)` / `min(…)` / … argument | All lists referenced in that argument must have the **same** length |
| **Between** separate reductions in one `calc()` | **Independent** lengths allowed: `sum(a) + min(b)` when `a` and `b` differ in length |
| **After** reductions complete | Only **scalars** remain; `+ - * /` combines reduction results on the **host** (“scalar glue”) |

**Invalid — scalar-only reduction:**

```text
pi = 3.14:f64
mg.calc('sum(pi)')                 -- math_gpu.calc.type: no list in argument
```

**Valid — broadcast scalar inside argument:**

```text
values:f32[] = [1:f32, 2:f32, 3:f32]
mg.calc('sum(values - 1.5:f32)')
```

**Valid — compose two domains:**

```text
mg.calc('sum(a) + max(b)')         -- length(a) may differ from length(b)
```

### Result types from aggregates

| Reduction argument element type | Typical `sum` / `min` / `max` / `avg` result |
|---------------------------------|-----------------------------------------------|
| `f32[]` | `f32` |
| `f64[]` | `f64` |
| `s32[]`, `u32[]`, narrow `s8`/`u8`/`s16`/`u16` | Same integer kind as the argument |
| `s64[]` / `u64[]` | `s64` / `u64` respectively |
| **`count(…)`** | Always **`s64`** |

When you write `sum(a) + count(b)` on integer lists, the implementation promotes glue operands so `count` (always `s64`) combines with the other reduction’s scalar kind without silent wrong narrowing.

### Nested reductions

`sum(a) + max(b)` — **allowed** (two reduction roots, scalar glue).

`sum(max(a))` — **not allowed** (aggregate nested inside another aggregate argument).

---

## `filter(cond, expr)`

`filter` selects elements **by index**; it is not a SQL-style grouped aggregate.

### Where it is allowed

| API | `filter` as root? |
|-----|------------------|
| **`calc_list('filter(cond, expr)')`** | **Yes** — returns compacted **LIST** (length **K ≤ N**) |
| **`calc('sum(filter(...))')`** etc. | **Only inside** a reduction argument — not `calc('filter(...)')` alone |

### Rules (same family as one reduction argument)

- **`cond` must contain at least one list** (variable or path), so the domain length **N** is defined.
- Every list in **`cond`** and **`expr`** within that `filter(...)` call has length **N**.
- For each index `i`, if **`cond(i)`** is numerically **non-zero**, the result includes **`expr(i)`**; otherwise the index is **omitted** (no zero-fill).
- Result list element type = type of **`expr`**.
- **`N = 0`** → empty list.

### `filter` then aggregate

| Expression | Meaning |
|------------|---------|
| `sum(filter(c, v))` | Sum **`v(i)`** only where **`c(i)`** is true — domain for sum is **K** elements after compaction |
| `count(filter(c, v))` | **`K`** (number of kept indices), **not** **N** |
| `sum(filter(c, v) - k)` | Compact first, then subtract scalar **`k`** per kept element, then **`sum`** (supported for **`f32`** today) |
| `min(filter(c, v))` with **K = 0** | **`math_gpu.calc.range`** (same empty rule as `min` on `[]`) |

**Worked example** (`f32`):

```text
a:f32[] = [1:f32, 2:f32, 3:f32, 4:f32]
b:f32[] = [0:f32, 2:f32, 1:f32, 3:f32]
-- b > 1 at indices 1 and 3 → a+b values 4 and 7
picked = mg.calc_list('filter(b > 1, a + b)')   -- length 2
s1 = mg.calc('sum(filter(b > 1, a + b))')        -- 11
s2 = mg.calc('sum(filter(b > 1, a + b) - 2)')   -- 7
n  = mg.calc('count(filter(b > 1, a + b))')     -- 2:s64
```

**Debug workflow:** always prefer **`calc_list('filter(...)')`** to inspect **`K`** and values before trusting a scalar **`sum`/`count`**.

**Current typing milestone:** `filter` + aggregates beyond the examples above are **`f32[]`**-centric; other list kinds will follow the same §15.9 rules when extended.

---

## Quick reference — behaviors users confuse most

| Topic | Remember |
|-------|----------|
| **`count(expr)`** | Length **N** of the argument’s list domain, not “how many true” |
| **`count(filter(c,e))`** | Length **K** after filter |
| **`avg`** | Always **sum ÷ N** (host divide); parallel float sum may differ slightly in the last ulps |
| **Empty list in `calc_list`** | Empty result list |
| **Empty list in `sum`/`count`** | **0** |
| **Empty list in `min`/`max`/`avg`** | **`math_gpu.calc.range`** |
| **`sumif` / `countif` names** | Not built-in — use **`filter` + aggregate** |
| **CPU fallback** | None — GPU unsupported stays unsupported |
| **WASM / FlEditor** | Module not available — use **`math`** or host-native build with **`math_gpu=1`** |

---

### `calc_list` only — no aggregate root

```text
use native math_gpu with mg
use native list with L
use native io with out

#main
  a:s32[] = [1, 2, 3]
  b:s32[] = [4, 5, 6]
  r = mg.calc_list('a + b')
  out.outln(L.get(r, 0))
  OK
```

### Lossy promotion tag

Some mixed `s64`/`u64` with `f64` promotions need an explicit tag on **`calc_list`** (not on `calc`):

```text
d = mg.calc_list('s64_list + 1.0'; lossy)
```

Strict mode (default) rejects precision-losing promotion; see regression notes in `test/cases/math_gpu/README.md` (`#216` / `#217`).

### Inspect a filtered vector (`filter` as root)

```text
a:f32[] = [1:f32, 2:f32, 3:f32, 4:f32]
b:f32[] = [0:f32, 2:f32, 1:f32, 3:f32]
picked = mg.calc_list('filter(b > 1, a + b)')
```

Returns a **shorter** list (length **K ≤ N**): only indices where `cond` is true (non-zero). Useful for debugging before aggregating.

---

## `calc()` — more examples

```text
use native math_gpu with mg

#main
  values:f32[] = [1.5:f32, 2.0:f32, 3.25:f32]
  total = mg.calc('sum(values)')
  stats = mg.calc('sum(a) + max(b) * avg(c) - count(d)')
  OK
```

Integer slice (same grammar, typed RPN + integer reduce shaders):

```text
row:s32[] = [10, 20, 30]
mg.calc('sum(row - 2)')
mg.calc('min(row) + max(row)')
```

Regression anchors: `test/cases/math_gpu/README.md` coverage matrix (`#214`–`#282`).

---

## Typed coverage (summary)

| Kind | `calc_list` | `calc()` aggregates |
|------|-------------|---------------------|
| `f32[]` / `f64[]` | ✅ | ✅ (`f64` needs device `shaderFloat64`) |
| `s32[]` / `u32[]` / `s8`/`u8`/`s16`/`u16` | ✅ | ✅ (narrow ints use width-32 reduce paths) |
| `s64[]` / `u64[]` | ✅ | ✅ (needs `shaderInt64` for relevant RPN/reduce) |

**Capability gaps:** tests use `mods = "gpu:f64"`, `gpu:s64`, `gpu:s16`, etc., from `bin/flvm --gpuflags`. Without a capability, expect **`math_gpu.calc.gpu_unsupported`**. Details: `test/cases/math_gpu/README.md`.

**Floating-point reductions** may associate in a different order than sequential CPU summation; stay within normal `f32`/`f64` tolerance.

---

## PANIC sub-reasons (common)

| Situation | Reason |
|-----------|--------|
| Bad expression syntax | `math_gpu.calc.syntax` |
| Unknown variable | `math_gpu.calc.unknown_var` |
| Type / length mismatch | `math_gpu.calc.type` |
| Strict slot mismatch | `type.calc.type` |
| Division / mod by zero (GPU-detected) | `math_gpu.calc.divzero` |
| Empty `min`/`max`/`avg`, invalid numeric result | `math_gpu.calc.range` |
| GPU / capability / unsupported expr | `math_gpu.calc.gpu_unsupported` |
| Bad string argument | `math_gpu.calc.arg` (via native wrapper) |

For `calc_list`, the same family applies (`math_gpu.calc.*`). With **`?`** / **`~`**, behavior matches other natives.

---

## Relation to `math` / `math.calc`

| | **`math`** | **`math_gpu`** |
|---|-----------|----------------|
| Execution | CPU | GPU (Vulkan) |
| Lists in expressions | Aggregations on one list (`sum(xs)`) | Element-wise expressions + explicit `sum(expr)` inside string |
| Optional | WASM ✅ | Native only, `math_gpu=1` |
| Power / full libm in strings | `^` in `math.calc` | Not a drop-in replacement; see supported ops above |

Use **`math`** for small scalar work and WASM. Use **`math_gpu`** when lists are large enough to amortize upload + dispatch.

---

## Introspection

In a file that declares `use native math_gpu`, **`io.docs('math_gpu')`** prints native signatures (`calc`, `calc_list`). See [IO.md §2.1](../IO.md#21-introspection-iodocs).

Implementation: `src/lib/flat_math_gpu_calc.c`, `src/lib/mod_math_gpu.c`. Regression suite: `bin/run_tests -e math_gpu -y4` after `make math_gpu=1 flvm flc bin/libflat_math_gpu.so`.