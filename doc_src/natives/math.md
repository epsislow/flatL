# Native module `math`

Scalar **libm** helpers, simple **list aggregations**, and numeric constants. **Optional** — declare before use:

```text
use native math with m
```

Does **not** load `math.trig`, `math.stats`, or `math.mdim`; each optional module needs its own `use native` line. For **rectangular numeric arrays** (matrix add, `matmul`, …), see [math_mdim.md](./math_mdim.md).

**Availability:** native ✅ · WASM ✅ (`math*` embedded in WASM; plugins `.so` on Linux). Matrix: [README.md § WASM](./README.md#wasm-availability).

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `m.sqrt(9) -> r` |
| Assignment | `n = math.pow(2, 10)` |
| Canonical name | `math.floor_mod(-7, 3) -> r` |
| Alias (with `with m`) | `m.sum(xs) -> s` |

## Constants (no arguments)

| Call | Returns |
|------|---------|
| `num_pi()` | π |
| `num_tau()` | 2π |
| `num_e()` | Euler’s **e** |

π and τ are also available from **`math.trig`** for backward compatibility.

## Scalar libm

| Call | Description |
|------|-------------|
| `pow(x, y)` | Power |
| `sqrt(x)` | Square root (**x ≥ 0**) |
| `exp(x)` | e^x |
| `log(x)`, `log10(x)` | Natural / base-10 log (**x > 0**) |
| `floor(x)`, `ceil(x)` | Rounding toward −∞ / +∞ |
| `round(x)` | Half away from zero |
| `mod(x, y)` | **fmod** — remainder with sign of **x** |
| `floor_mod(a, b)` | Euclidean modulo (**b ≠ 0**); e.g. `floor_mod(-7, 3)` → 2 |
| `conv_unit(v, from, to)` | Convert **NUMBER** quantity between units (see below) |

## Aggregations on one list

Argument **`xs`**: **LIST** of **NUMBER**, length **≥ 1**. Empty list → I/O error.

| Call | Returns |
|------|---------|
| `sum(xs)` | Sum |
| `min(xs)` | Minimum |
| `max(xs)` | Maximum |

## `calc(expr)` — arithmetic expressions

Evaluate a **STRING** expression and return a **NUMBER**. Use this when you need infix operators (for example `B = math.calc('A * 2')`); plain assignment RHS still accepts only a single literal or variable, not `A * 2`.

| Call | Returns |
|------|---------|
| `calc(expr)` | **NUMBER** — result of evaluating **expr** |
| `calc(expr ; "u8")` | **NUMBER** — range-checked for tag tip numeric (`type.calc.range`); tag invalid → `type.tag.not_accepted` |

**Argument `expr`:** a **STRING** (literal `'…'` / `"…"`, or a variable holding STRING / REF). The string body is the expression text (no surrounding quotes).

**Variables** in the expression must evaluate to **NUMBER**, including **object paths** (same rules as expression suffixes elsewhere):

```text
M.calc('o.qty + o.stocks[1].qty + idx')
```

Path tokens: `ident` + ( `.segment` | `[index]` )*; leaf must be **NUMBER** or **`math.calc.type`**.

### Operators (precedence, high → low)

| Level | Operators | Notes |
|-------|-----------|--------|
| 1 | `^` | Power, **right-associative** (`2 ^ 3 ^ 2` → `2 ^ (3 ^ 2)`). Same as `math.pow`. |
| 2 | Unary `+` / `-` | Unary minus binds **below** `^` (`-2 ^ 2` → **-4**, not 4). |
| 3 | `*`, `/`, `%`, `%%` | `%` = **fmod** (like `math.mod`); `%%` = **floor_mod** (like `math.floor_mod`). |
| 4 | `+`, `-` | Addition / subtraction. |
| Grouping | `( … )` | Overrides precedence. |

Whitespace between tokens is ignored. **Identifiers** (`A`, `foo_bar`) refer to program variables and must be **NUMBER**.

### Examples

```text
use native math with m

#main
  A = 6
  m.calc('(A + 2) * 3') -> r1
  m.calc('-2 ^ 2') -> r2
  m.calc('-7 %% 3') -> r3
  io.outln(r1)
  io.outln(r2)
  io.outln(r3)
  OK
```

Output:

```text
24
-4
2
```

### PANIC sub-reasons (no `?` / `~`)

On failure without line modifiers, the VM reports **`unhandled PANIC:`** with a dotted reason:

| Situation | Reason |
|-----------|--------|
| Invalid expression (bad token, unbalanced `)`, trailing garbage) | `math.calc.syntax` |
| Unknown identifier in the expression | `math.calc.unknown_var` |
| Variable exists but is not **NUMBER** | `math.calc.type` |
| Division or modulo by zero (`/`, `%`, `%%`) | `math.calc.divzero` |
| Bad `calc` argument (not STRING, parse error, empty string) | `math.calc.arg` |
| Non-finite result (NaN / infinity from evaluation) | `math.calc.range` |

With **`?`** or **`~`**, behavior matches other natives (silent skip or `#or` branch); sub-reasons appear only when a panic would actually run (trace / stderr).

Implementation: `src/lib/flat_math_calc.c`, handler in `src/lib/mod_math.c`.

## `conv_unit(v, from, to)` — unit conversion

Convert a numeric quantity between compatible units. **`from`** and **`to`** are **STRING** literals or variables (symbols are case-insensitive).

| Call | Returns |
|------|---------|
| `conv_unit(v, from, to)` | **NUMBER** in unit **`to`** |
| `conv_unit(v, from, to ; lossy)` | same, without strict round-trip check |

### Supported units (v1)

| Category | Symbols | Notes |
|----------|---------|--------|
| **Data (bytes)** | `B`, `byte`, `bytes` | Base **B** |
| | `KB`, `MB`, `GB`, `TB` | Decimal SI (1000^n) |
| | `KiB`, `MiB`, `GiB`, `TiB` | Binary IEC (1024^n); **not** interchangeable with `MB` / `MiB` |
| **Length** | `mm`, `cm`, `dm`, `m`, `km` | Base **m** |
| | `in`, `ft`, `yd`, `mi` | US / imperial constants |
| **Mass** | `g`, `kg`, `t` | Base **kg** (`t` = metric tonne) |
| **Time** | `ms`, `s`, `sec`, `secs`, `min`, `h`, `hr`, `d`, `day` | Base **s** |

Cross-category conversion (e.g. `MB` → `cm`) → **`math.unit.category`**. Unknown symbol → **`math.unit.unknown`**.

### Strict vs `lossy`

- **Default (strict):** after computing **`out`**, the runtime converts **`out`** back **`to → from`** and compares to **`v`** with **NUMBER** equality. Mismatch → **`math.unit.precision`** (input may be fractional; the check applies to the **returned** value, not “integers only”).
- **`; lossy`:** return the computed **`out`** without that round-trip check (best **f64** approximation; IEEE rounding may apply).

Non-finite **`v`** or non-finite result → **`math.conv_unit.range`**. Bad arity / non-string units → **`math.conv_unit.args`**.

### Examples

```text
use native math with m

#main
  m.conv_unit(16, 'MB', 'B') -> bytes
  m.conv_unit(16, 'cm', 'm') -> meters
  m.conv_unit(1.5, 'MiB', 'GiB') -> gib
  m.conv_unit(1, 'mi', 'km'; lossy) -> km
  io.outln(bytes)
  io.outln(meters)
  io.outln(gib)
  io.outln(km)
  OK
```

### PANIC summary

| Reason | When |
|--------|------|
| `math.conv_unit.args` | Not three arguments, bad **NUMBER** / **STRING** |
| `math.unit.unknown` | Unrecognised unit symbol |
| `math.unit.category` | `from` and `to` in different categories |
| `math.unit.precision` | Strict mode: round-trip **`to → from`** ≠ **`v`** |
| `math.conv_unit.range` | NaN / infinity |
| `type.tag.not_accepted` | Tag other than **`lossy`** (or empty tag section only) |

Implementation: `src/lib/flat_math_units.c`, handler in `src/lib/mod_math.c`.

## Random (`seed` / `random`)

Per-VM RNG (`flat_rng`) — also used by `hash.randomBytes` in the same VM. **Not** cryptographic. Each VM **auto-seeds** at start; `seed` overrides its own VM RNG.

| Call | Returns | Notes |
|------|---------|--------|
| `seed(n)` | NULL | Sets RNG state from NUMBER |
| `random()` | **f64** in `[0, 1)` | Optional tag: only `f32` / `f64` |
| `random(min, max)` | **u32** in `[min, max]` **inclusive** (default) | Bounds must be whole numbers; `min ≤ max` |
| `random(min, max ; "i64")` | tagged integer inclusive | Same bounds rules |
| `random(min, max ; "f64")` | float in half-open `[min, max)` | `min < max` |

**There is no** `random(max)` — use `random(0, max)`.

Typical seed:

```text
use native math with m

#main
  m.seed(clock.now_us())
  m.random(1, 100) -> secret
  OK
```

| Panic | When |
|-------|------|
| `math.seed.args` | Bad / missing seed |
| `math.random.args` | Not 0 or 2 args |
| `math.random.range` | `min > max` / empty float interval |
| `math.random.bounds` | Non-whole bounds in integer mode |
| `math.random.tag` | `random()` with a non-float type tag |

## Two scalars (distinct names)

| Call | Returns |
|------|---------|
| `sum2(a, b)` | **a + b** |
| `min2(a, b)` | Minimum of **a**, **b** |
| `max2(a, b)` | Maximum of **a**, **b** |

### Example

```text
use native math with m
use native list with L

#main
  L.pack(1, 2, 3) -> xs
  m.sum(xs) -> s
  m.min2(3, 7) -> lo
  m.floor_mod(-7, 3) -> r
  io.outln(s)
  io.outln(lo)
  io.outln(r)
  OK
```

Output:

```text
6
3
2
```

## Source layout

| File | Role |
|------|------|
| `src/lib/mod_math.c` | Handlers |
| `src/lib/flat_math_calc.c` | `calc` expression parser |
| `src/lib/flat_math_units.c` | `conv_unit` unit table and conversion |
| `src/common/flat_rng.c` | Per-VM RNG for `seed` / `random` |
| `src/lib/plugin_math_entry.c` | Plugin entry |
| `include/flat_native.h` | IDs `FLAT_NATIVE_MATH_*` |

Build: **`bin/libflat_math.so`** on Unix (`make all`).

## Semantic details and edge cases

### Scalar operations

All scalar functions accept NUMBER operands; they do not implicitly parse STRING values. `sqrt` rejects values below zero. `log` and `log10` reject values less than or equal to zero. `floor` rounds toward negative infinity, `ceil` toward positive infinity, and `round` uses half-away-from-zero (`round(-1.5)` is `-2`). `mod` uses C `fmod`, so the remainder has the sign of the left operand. `floor_mod(a, b)` computes `a - floor(a / b) * b`; the result follows the divisor's sign and is zero-divisor guarded.

The native handlers do not add a general finite-result check to every libm scalar operation. Domain/overflow behavior beyond the explicit checks above follows the underlying C math library and runtime NUMBER representation. If a finite result is required, validate it at the application boundary.

### List aggregations

`sum`, `min`, and `max` require a non-empty LIST whose elements are all NUMBER values with the **same numeric descriptor/tag**. A list mixing, for example, different typed numeric descriptors is rejected even though every element is numerically represented as NUMBER. The aggregation returns an untagged NUMBER. The operations scan the list in its existing order; `sum` uses ordinary sequential floating-point addition.

### `sum2`, `min2`, and `max2`

These functions accept two NUMBER operands and return their arithmetic result. They also support an optional numeric result tag through the native type-tag syntax; the result is range-checked and converted to that requested numeric type. The list aggregations do not use this two-operand result-tag path.

### Random number generation

The RNG is per VM and shared with `hash.randomBytes` in that VM. `seed(n)` resets that VM's RNG state. A non-negative whole NUMBER in the unsigned 64-bit range is used as the integer seed; other NUMBER bit patterns are copied into the seed state. `random()` returns a unit-interval floating value in `[0, 1)` and accepts only `f32`/`f64` result tags.

`random(min, max)` uses inclusive integer bounds by default and produces a `u32` result, so the resulting value must fit the `u32` range. An integer result tag can request another supported integer type, with its normal range check. A floating result tag (`f32` or `f64`) selects a half-open interval `[min, max)` and requires `min < max`. Integer mode requires whole-number bounds and `min <= max`.

## Worked example — mixed-sign modulo and homogeneous aggregation

```text
use native math with m
use native list with L

#main
  m.mod(-7, 3) -> c_remainder
  m.floor_mod(-7, 3) -> floor_remainder
  L.range(-3, 4) -> values
  m.sum(values) -> total
  io.outln(c_remainder)
  io.outln(floor_remainder)
  io.outln(total)
  OK
```

The two remainder functions intentionally differ for negative operands: `mod(-7, 3)` is `-1`, while `floor_mod(-7, 3)` is `2`.
