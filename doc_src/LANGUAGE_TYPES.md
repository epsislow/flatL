# flatL — language types & runtime limits

Documentation index: [README.md](./README.md) (English).

Normative reference for **value types**, **STRING ref pool**, and **limits** in the VM (`flvm` v0.2+).  
Architecture overview: [SPECIFICATION.md](./SPECIFICATION.md). Tooling: [TOOLCHAIN.md](./TOOLCHAIN.md).

**Typed bind (T1–T4):** optional **`name:type`** / **`name:<schema>`** / **`name:/expr`** on **ASSIGN**, plus **path assign** — [TYPED_BIND.md](./TYPED_BIND.md). Untyped binds behave as before (logical `VAL_*` only).

---

## 1. Value types (logical)

The language exposes five logical value kinds. There is **no separate BLOB type** — large byte content uses **STRING / REF**.

| Type | Examples in source | VM tag |
|------|-------------------|--------|
| **BOOL** | `ok = true`, `ok = false` | `VAL_BOOL` |
| **NUMBER** | `n = 42`, `n = -3.5` | `VAL_NUMBER` (AM-NUM: whole/decimal with explicit storage metadata) |
| **STRING** | `'hello'`, `"path"`, `^414243^hex`, long data via ref | `VAL_STR_INLINE` or `VAL_STR_REF` |
| **LIST** | `[1, 'a', { x: 1 }]`, `__list__()` | `VAL_LIST` (pool id) |
| **NULL** | literal **`null`**, `json.parse('null')`, `json.parse('')` | **`VAL_NULL`** (not `VAL_EMPTY`; guards `x == null`) |
| **OBJECT** | `{ qty: 3, name: 'x' }`, `obj.empty()` (optional native) | `VAL_OBJECT` (pool id) |

**LIST** and **OBJECT** are **distinct** types (JSON array vs object). Either may nest the other as elements or field values.

**Construction (v0.3):**

- Literals: `items = [1, 2]`, `doc = { id: 'a', n: 2 }` (keys: identifier or quoted string).
- Bootstrap helpers (legacy; prefer natives): `__list__()`, `__list_push__(list, val)`, … — **OBJECT** uses optional **`obj.*`** ([natives/obj.md](./natives/obj.md)): `empty`, `get`, `set`, `has`, `len`, `remove`, `keys`, `values`.
- **`obj.set`** / **`obj.remove`** return a **new** object (copy-on-write); the old binding is unchanged.

**`foreach`:** on a **LIST**, binds each element (any type). On a **STRING**, legacy comma-separated CSV iteration still works.

**Mixed logical-type comparison** (`==`, `>=`, …): different logical value kinds do not implicitly coerce. In particular, STRING/BOOL/NULL are not converted to NUMBER. Strict numeric storage types (`u8`, `u16`, `s32`, `f32`, etc.) all use the logical `VAL_NUMBER` kind and are compared by their represented numeric values, even when their declared widths or signedness differ. Comparisons must preserve the exact values represented by both operands; they must not narrow or lose integer precision. See [STRICT_TYPES.md](./STRICT_TYPES.md) §8.

**Datetimes (no `VAL_DATE`):** calendar values are **STRING**; absolute instants use **NUMBER** = **Unix seconds UTC** (`date.now()`, `date.parse_auto`, …). See [natives/date.md](./natives/date.md).

---

## 2. STRING — INLINE vs REF

| Storage | When | Limit |
|---------|------|--------|
| **INLINE** | Quoted literal length ≤ **127** UTF-8 bytes | `FLAT_INLINE_STR_MAX` |
| **REF** | Literal >127 bytes (auto-promote), `__ref__(...)`, future `file.read`, natives | Pool limits below |

Program text always uses **string** syntax; INLINE vs REF is internal.

### Blob literals (`^…^hex|bin|oct|b32|b64`)

Static **binary** STRING literals (core language — not `enc`):

```text
buf:t3 = ^a0 49 c0^hex
buf:t3 = ^A049C0^hex:t3
raw = ^deadbeef^hex
empty = ^^hex
b = ^01000001 01000010^bin          -- "AB"
o = ^101 102 103^oct                -- "ABC" (octal bytes)
x = ^CPNMU^b32                      -- "foo" (RFC 4648 base32hex; pad optional)
y = ^Zm9v^b64                       -- "foo" (RFC 4648 base64; or ^Zm9v^b64 / ^Zm8=^b64)
```

| Rule | Detail |
|------|--------|
| Form | `^` *payload* `^(hex\|bin\|oct\|b32\|b64)` optional `:t` / `:tN` |
| Whitespace | **spaces and tabs ignored** in payload; no newlines; **no escapes** |
| Empty | `^^hex` / `^^bin` / `^^oct` / `^^b32` / `^^b64` → empty STRING |
| **hex** | Digits `0-9a-fA-F`; **2 chars → 1 octet**; odd count → `lit.hex.odd` |
| **bin** | Digits `0`/`1`; count must be multiple of **8** → else `lit.bin.align` |
| **oct** | Digits `0-7`; groups of **3** per byte (`000`–`377`) → else `lit.oct.align` / `lit.oct.range` |
| **b32** | RFC **4648 base32hex**: `0-9` / `A-V` (case-insensitive), **5 bits**/digit; optional trailing `=` |
| **b64** | RFC **4648 base64**: `A-Za-z0-9+/` (**case-sensitive**), **6 bits**/digit; optional trailing `=`; quantum tipic **4 caractere → 3 octeți** |
| Align (b32/b64) | leftover bits after packing must be 0 → else `lit.b32.align` / `lit.b64.align` |
| `^…^` scanning | Treated like a quoted zone so padding `=` is not FlatL `==` / assign |
| `:tN` on literal | **Compile** check: decoded byte length ≤ N → `lit.<codec>.len` |
| LHS `:tN` | Still enforced at assign (`type.assign.string.len`) |
| Runtime decode | Use **`enc.decode`** (module) — not `^/var^…` |

`math.calc` still uses `^` for **power** inside its expression STRING; that is unrelated to blob literals on FlatL lines.

### String pool

- Entries: owned buffer **or** **slice view** (variant A): `{ parent_id, offset, len }`.
- **Refcount** on parent while views exist.
- Freed when the VM run ends (`flat_pool_destroy`).

### Slicing strings

Use the core native **`str.slice(s, start, end)`** — half-open byte range **`[start, end)`**, same convention as **`list.slice`**.

```text
head = str.slice(body, 0, 4)
```

- **`s`** may be INLINE STRING or STRING REF (including **`__ref__(...)`** bodies).
- Result is a new STRING (INLINE or REF); large slices may allocate in the pool.
- Requires **`0 <= start <= end <= len(s)`**; otherwise assign / `->` fails silently.
- The old parser helper **`__slice__(s, start, len)`** is **removed**; use **`str.slice(s, start, start + len)`**.

### Test / bootstrap helper

```text
body = __ref__('...long content...')
```

Allocates pool copy. Replaced by natives (e.g. `file.read`) later — not for production `.fl`.

---

## 3. BOOL

| Rule | Detail |
|------|--------|
| Literals | `true`, `false` (unquoted) |
| Guards | `ok == true`, `ok == false` |
| Storage | 0 / 1 |

---

## 4. NUMBER

| Rule | Detail |
|------|--------|
| Literals | Decimal integer or float (`strtod`) |
| Guards | `==`, `>=`, `<=`, `>`, `<` (both sides must be NUMBER) |
| Invalid | NaN, Inf rejected at parse |
| Internal | `double` |

---

## 5. Limits (v0.2)

| Constant | Value | Meaning |
|----------|-------|---------|
| `FLAT_INLINE_STR_MAX` | 127 | Max INLINE string bytes |
| `FLAT_MAX_VARS` | 32768 | Max **distinct bind names** per one VCX context (`var_slots` / `create` / `createAuto` ceiling) |
| `FLAT_POOL_MAX_SLOTS` | 4096 | Default max live STRING REF slots (owned + views) |
| `FLAT_POOL_MAX_CHUNK` | 16 MiB | Max single allocation |
| `FLAT_POOL_MAX_TOTAL` | 64 MiB | Default max sum of owned bytes |
| `FLAT_VAR_NAME_MAX` | 63 | Identifier length |
| `FLAT_COLL_MAX_LISTS` | 2048 | Default max live LIST values in pool |
| `FLAT_COLL_MAX_OBJECTS` | 256 | Default max live OBJECT values in pool |
| `FLAT_LIST_MAX_ELEMS` | 1024 | Default max elements per LIST |
| `FLAT_OBJ_MAX_KEYS` | 128 | Default max keys per OBJECT |
| `FLAT_OBJ_KEY_MAX` | 127 | Max key string bytes |

Overflow → **PANIC** with a stable reason (`pool.full`, `list.full`, `list.elems`, `object.full`, `assign.alloc`, …). Prefix the line with **`?`** / **`~`** for silent skip or `#or` (same as other natives).

**Per-program overrides** (file header, before `#block`):

| Directive | Controls | Default |
|-----------|----------|---------|
| `@list:maxElements` | Elements per LIST | 1024 |
| `@list:maxLive` | Live LIST values per VM run | 2048 |
| `@obj:maxFields` | Fields per OBJECT | 128 |
| `@obj:maxLive` | Live OBJECT values per VM run | 256 |
| `@string:maxInline` | Maximum bytes stored INLINE | 127 |
| `@string:poolSlots` | Live STRING REF slots | 4096 |
| `@string:poolTotalBytes` | Total owned STRING bytes | 64 MiB |

Each directive accepts a positive integer or **`-1`** (no practical FlatL-level cap; host memory and allocator limits still apply). In the runtime, **`-1`** is resolved by `flat_runtime_limit_resolve` to **`INT32_MAX / 4`** (about **536 870 911**) for list elements, object fields, and the corresponding live-pool caps — not mathematical infinity. Directives are serialized in the FB7 **PLMT** section. `@string:maxInline` cannot exceed **`FLAT_INLINE_STR_MAX`** (127-byte inline storage). These settings change core pool limits; individual native APIs with fixed-size temporary buffers or external format limits may impose lower independent ceilings. See [SPECIFICATION.md](./SPECIFICATION.md) §1.1.

**VCX vs pools:** each context has its own name table (capacity `vars_max`); STRING REF, LIST, and OBJECT limits above are **per VM run** (shared by all contexts). See [natives/vcx.md](./natives/vcx.md) § *VCX capacity vs value payload* and [natives/mem.md](./natives/mem.md) § *Names vs payload*.

---

## 5. Collection memory (`bindCount`, `free`)

LIST and OBJECT slots in the VM collection pool use **reference counting** (**`bindCount`**) per slot id. The limits **`FLAT_COLL_MAX_LISTS` (2048)** / **`FLAT_COLL_MAX_OBJECTS` (256)** apply to **live** values (**`bindCount > 0`**), not total ids ever allocated — freed slots may be **reused**.

| Mechanism | Behavior |
|-----------|----------|
| **`var = …` / `… -> var`** | **Unbind** previous value of **`var`** (decrement **`bindCount`**); bind new value (**increment**) |
| **`free(var)`** | Keyword — unbind **`var`**; set **`var = null`**. **No-op** if **`var`** is already **`null`** or holds a scalar (NUMBER / BOOL / INLINE STRING). Idempotent. |
| **Nested values** | A LIST/OBJECT that stores another LIST/OBJECT/REF in an element or field increments that slot’s **`bindCount`**. |
| **COW natives** (`list.push`, …) | New slot for the result; old bindings unchanged until reassigned or **`free`**. |

**STRING REF** pool uses the same retain/release model (`flat_pool_retain` / `flat_pool_release` via assign / `free` / nested binds). Alias (`b = a`) increments the slot; the last release reaps it. Pool-view slices pin the parent while the view lives.

**Compile:** **`free(ghost)`** when **`ghost`** was never assigned in that block → **compile error**.

---

## 6. Static slot contracts (strict types)

**Normative:** [STRICT_TYPES.md](./STRICT_TYPES.md) · [TYPED_BIND.md](./TYPED_BIND.md).

### T1 (implemented)

| Form | Meaning |
|------|---------|
| `a:u8 = 3` | Contract on **`(VCX, slot)`**; value checked on every assign |
| `a = 5` | Keeps existing contract; value must still fit |
| `free(a)` | Clears value **and** contract (extends §5) |
| `a:t8 = "hi"` | Max **8** UTF-8 bytes on bind |
| `items:l = [1]` / `doc:o = {}` | Open LIST / OBJECT container |

**Supported type tokens (T1):** see table below and [TYPED_BIND.md §3](./TYPED_BIND.md#3-type-catalog-v1).

#### Strict type tokens (T1) — limits

| Token | Meaning | Limit / range at assign |
|-------|---------|-------------------------|
| `u8` | unsigned 8-bit | `0` … `255` |
| `u16` | unsigned 16-bit | `0` … `65535` |
| `u32` | unsigned 32-bit | `0` … `4294967295` |
| `u64` | unsigned 64-bit | exact `uint64_t` storage; untyped decimal sources remain limited by `double` precision |
| `s8` | signed 8-bit | `−128` … `127` |
| `s16` | signed 16-bit | `−32768` … `32767` |
| `s32` | signed 32-bit | `−2^31` … `2^31−1` |
| `s64` | signed 64-bit | exact `int64_t` storage; untyped decimal sources remain limited by `double` precision |
| `f32`, `f64` | float | stored as IEEE-754 `float` / `double`; assignment narrowing is checked |
| `b` | bool | `true` / `false` |
| `t` | short string | alias **`t127`** — max **127** UTF-8 bytes |
| `tN` | bounded string | **`N`** octeți max la assign, **`1 ≤ N ≤ 8192`** (ex. `t255`, `t8192`); peste cap → **`type.assign.string.len`** |
| `s` | unbounded string | Orice INLINE/REF; la assign verifică doar tipul STRING (cap = pool / pragmas), analog **`l`** / **`o`** |
| `tX` | bounded string | **`X`** = max UTF-8 bytes, **`1` ≤ X ≤ `127`** (`t8`, `t255` invalid) |
| `l` | open list | any `VAL_LIST` (no element check) |
| `o` | open object | any `VAL_OBJECT` |
| `<schema>` | closed object | keys ⊆ schema; missing → `null` on `{}` |
| `<schema>[N]` | schema list **field** | max **`N`** elements (`0` = unbounded `[]` in spec) |
| `xs:<schema>[N]` | list **slot** | variable holds `VAL_LIST` of `<schema>`; max length **`N`** |

**AM-NUM storage:** `VAL_NUMBER` carries `num_class` (`whole` / `decimal`) and `num_stor`. Whole values use exact signed or unsigned integer storage (`u8`…`u64`, `s8`…`s64`); decimal values use `f32` or `f64` storage. An explicit literal suffix such as `0.1:f32` rounds to IEEE-754 `float`; assigning an existing `f64` value to an `f32` slot remains loss-checked.

**String aliases:** `t` without a number is **`t127`** (maximum 127 UTF-8 bytes). **`s`** is the unbounded STRING type: it accepts any STRING representation (INLINE or REF) and does not impose an additional type-level byte ceiling; the active string-pool limits and allocation limits still apply. `@string:maxInline` affects INLINE eligibility, not the maximum length of a REF STRING.

**List slots vs paths:** in `name:<stock>[4] = …`, the **`[4]`** is part of the **type** (capacity), not `name[4]` path syntax. Real paths use `.` or `[` **after** the type, e.g. `row.stocks[0]`, `xs[0] = s` when `xs` is already `:<stock>[N]`.

**Panics (unhandled → exit 1):** `type.assign.range`, `type.assign.range.i64` (legacy untyped decimal source outside the exactly representable integer range), `type.assign.incompatible`, `type.assign.string.len`, `type.assign.list.len`, `type.assign.retype` (change `:type` without `free`), `type.compare.incompatible` (incompatible typed scalar comparison, such as different non-numeric scalar contracts or BOOL vs numeric).

**Compile:** **`:/expr`** on ASSIGN lhs is allowed; runtime reads STRING each run. **`<schema>`** on static lhs requires a **`<schema>:`** declaration; unknown schema → `type.schema.unknown` (compile) or `type.assign.schema.unknown` (dynamic STRING).

Logical kinds in §1 still apply; **NUMBER** remains one VM tag (`VAL_NUMBER`), but its payload uses the AM-NUM storage descriptor.

**`u64` / `s64`:** explicitly suffixed integer literals (for example `18446744073709551615:u64`) are parsed and stored as exact 64-bit integers. An untyped decimal literal is still parsed through `double`, so it cannot express every integer above **`2^53−1`** exactly. Use a `:u64` or `:s64` suffix when the full 64-bit range matters.

**AM-NUM (v0.5.0):** one tag **`VAL_NUMBER`** with **`num_class`** (`whole` / `decimal`) and **`num_stor`** (`u8`…`u64`, `s8`…`s64`, `f32`, `f64`). Typed literals use **`value:type`** (for example `18446744073709551615:u64`). Untyped numeric literals default to **`decimal`/`f64`**. Numeric equality and relational comparisons preserve exact whole-number ordering, including mixed signed/unsigned values; **`NaN`** comparisons raise **`type.compare.nan`**.

### T2 (schema objects) — done

### T3 (schema paths)
| Form | Meaning |
|------|---------|
| `myStock.qty = 9` | Validates field `qty` on slot `<stock>` |
| `myStock.extra = 1` | **`type.schema.field.unknown`** |
| `row:<var>.userId = 3` | Defines typed slot + sets path in one line |
| `O.set2(row.s.location, "A1")` | Same path engine as assign (materializes nested schema) |

### T2 recap (schema objects)

| Form | Meaning |
|------|---------|
| `<stock>:` … | Schema declaration (indented fields) |
| `row:<stock> = {}` | Closed object; missing fields → **`null`** |
| `row:<stock> = { qty: 1 }` | Extra keys → **`type.schema.field.unknown`** |

**GUARD** expressions may use **dotted paths** (e.g. `row.qty == null`).

### T4 dynamic bind (recap)

| Form | Meaning |
|------|---------|
| `s:/typeStr` | Dynamic type from STRING at each assign (`V.dSchemaAllow` / `V.dSchemaList`) |

### T5 constants and freeze

| Form | Meaning |
|------|---------|
| `const n:u16 = 1` | Immutable slot from first bind; re-assign → `type.const.assign` |
| `cfg:<schema> = {}` … `freeze(cfg)` | Mutable until `freeze(name)`; then assign/path → `type.freeze.assign` |
| `freeze(name)` | Same level as `free(name)`; flag on **(VCX, slot)** |
| `free(var)` | Clears value, type contract, frozen, and const |

**I/O:** `io.ctxout` / `io.ctxerr` on a **const** or **frozen** variable → `type.freeze.ctx`. **VCX** copy operations preserve frozen/const bits per slot.

### T4+ typed calc and I/O

| Form | Meaning |
|------|---------|
| `m.calc('a+b', 'u8')` | Check result in calc; overflow → `type.calc.range` |
| `m.calc('a+b') -> s:u32` | Check at assign when no 2nd arg |
| `io.in_num('p', 'u8')` | Read number in range; else `type.io.expect` |
| `io.inln('p', 't4')` | Line length ≤ 4; else `type.io.len` |

**Comparison (T4):** different logical value kinds do not implicitly coerce (`==` is false for ordinary mixed-kind values). Strict numeric types all use `VAL_NUMBER`, so different numeric contracts (for example `u8` vs `u16`, `s32` vs `u64`, or `u32` vs `f32`) compare by represented value and are not rejected merely because their contracts differ. The numeric comparison must preserve the exact value/order represented by both operands. Incompatible typed scalar contracts outside numeric comparison (for example `t8` vs `t16`, or BOOL vs numeric) raise **`type.compare.incompatible`**. Two **LIST** / **OBJECT** values → structural compare via **`json.stringify`** (no panic for shape mismatch).

**Phases:** T0 docs → **T1** → **T2** (schemas) → … — [TYPED_BIND.md §10](./TYPED_BIND.md#10-implementation-phases).

---

## 7. C API (for native libraries)

Header: `include/flat_value.h`

| Function | Purpose |
|----------|---------|
| `flat_pool_create` / `flat_pool_destroy` | Pool lifetime (VM owns one per run) |
| `flat_pool_alloc_copy` | Insert bytes → ref id |
| `flat_pool_slice` | View into existing ref |
| `flat_value_set_*` | Build `FlatValue` |
| `flat_value_equals` | Guard equality (STRING cross INLINE/REF; LIST/OBJECT by pool id) |
| `flat_coll_*`, `flat_list_*`, `flat_obj_*` | Collection pool (LIST / OBJECT) |
| `flat_value_retain` / `flat_value_release` | **`bindCount`** adjust for LIST/OBJECT handles |

Future: VM handle passed into natives for binding outputs; remaining `__list_*` helpers → `list.*` (partially done).

---

## 8. Related keywords

`OK`, `FAIL`, `call`, `foreach`, etc. are **language keywords**, not types.  
Dotted calls (`kv.get`) will return STRING REF via natives — see SPECIFICATION §1.1.1.

---

## 9. I/O (output & debug)

**Full normative spec:** [IO.md](./IO.md) (prompts, `->` binding, cancel/EOF, BOOL tokens, PANIC rules).

Summary:

| API | Effect |
|-----|--------|
| **`io.out` / `io.outln` / `io.outvar`** | Print to **stdout** (STRINGs raw; LIST/OBJECT debug form) |
| **`io.in` / `io.inln` / `io.in_num` / `io.in_bool`** | Read **stdin**; optional prompt STRING |
| **`str.to_num` / `str.to_bool`** | Parse STRING → NUMBER / BOOL (no stdin) |
| **`str.len` / `str.slice` / …** | Full **`str.*`** catalog: [natives/str.md](./natives/str.md) |
| **`… -> var`** or **`var = …`** | Bind result of `io.*` / `str.*` |

Host: `flvm --trace` / `--trace-vars` → **stderr**. Unhandled PANIC → stderr; recovered PANIC → silent on stderr.

Implementation: **`OP_NATIVE`** via **`src/lib/`** module registry (`io`, `str`, `json`).
