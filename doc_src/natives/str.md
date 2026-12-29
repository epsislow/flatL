# Native module `str`

**STRING** inspection, parsing, and construction. **Core** — always linked into `flvm` / `flatl`; call `str.*` directly. Optional alias:

```text
use native str with S
```

Then both `str.len('x')` and `S.len('x')` work.

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `str.concat('a', 'b') -> s` |
| Assign | `s = str.slice(body, 0, 4)` |
| Literals | `'hello'` (INLINE ≤127 B) or long literals / pool-backed REF |

Native calls on the **right-hand side** of **`=`** use the same handlers as **`->`**.

### Argument parsing (commas inside strings)

Handlers split the call’s inner argument list on **top-level commas**. Commas **inside** single- or double-quoted STRING literals do **not** split arguments. Nesting **`[` / `]`** and **`(` / `)`** is respected for depth only (same as other natives).

Example — three parts, one call:

```text
str.concat('a', 'b', 'c') -> abc
```

Example — separator with comma in split:

```text
str.split('a,b,c', ',') -> parts
```

## STRING kinds (INLINE vs REF)

| Kind | When | `str.*` behavior |
|------|------|------------------|
| **INLINE** | Short literals, many `io` / `str` results | Full byte access |
| **REF** | Long literals, `__ref__(...)`, large `concat` / `repeat` / `slice` results | Pool-backed; same APIs |

Most mutating-style operations (**`concat`**, **`slice`**, **`trim`**, **`lower`**, …) **allocate a new STRING** (INLINE if it fits, otherwise REF). They do not modify the input in place.

## Line modifiers and errors

See [SPECIFICATION.md](../SPECIFICATION.md) §1.2.2. On **recoverable** failure (wrong type, invalid parse, out-of-range slice, empty split separator, size limit, …):

| Modifier | Effect |
|----------|--------|
| *(none)* | **PANIC** — reason **`str.<fn>`** or **`str.<fn>.…`** (`.type` / `.args` / `.range` / `.sep` / `.size` / …) |
| **`?`** | No bind; next line runs |
| **`~`** | No bind; **`#or.*`** for that line |

Use **`?`** when you want the old silent-fail behavior (binding unchanged).

## Function reference

### Conversions (`str.to_*` / `str.from_num`)

No stdin.

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `from_num(x, decimals, group?)` | NUMBER, zecimale 0–15, grup mii opțional | STRING | **`str.from_num`**, **`str.from_num.group`**, **`type.tag.not_accepted`** |
| `to_num(s)` | 1 STRING | NUMBER | **`str.to_num.type`** / **`str.to_num`** (invalid text) |
| `to_bool(s)` | 1 STRING | BOOL | **`str.to_bool.type`** / **`str.to_bool`** |
| `to_date(s)` | 1 STRING | STRING `YYYY-MM-DD` | **`str.to_date.type`** / **`str.to_date`** |
| `to_time(s)` | 1 STRING | STRING `HH:mm:ss` | **`str.to_time.type`** / **`str.to_time`** |
| `to_datetime(s)` | 1 STRING | STRING (naive or `…Z`) | **`str.to_datetime.type`** / **`str.to_datetime`** |

#### `from_num` (NUMBER → STRING)

Virgula zecimală este mereu **`.`** (fără locale `ro`/`en`). Rotunjire: half away from zero (ca **`math.round`** pe scară).

| Mod | Sintaxă | Exemplu |
|-----|---------|---------|
| Fixed | `from_num(x, d)` | `from_num(10, 2)` → `"10.00"` |
| Trim zerouri | `from_num(x, d ; "trim")` | `from_num(10, 2 ; "trim")` → `"10"` |
| Grupare mii | `from_num(x, d, sep)` | `from_num(1234.5, 1, ",")` → `"1,234.5"` |
| Ambele | `from_num(x, d, "," ; "trim")` | `"1,234.5"` |

Al 3-lea argument: separator mii (STRING **un** caracter sau `""` = off). Tag **`trim`**: singurul format-tag acceptat la `;` (vezi [TYPE_TAGS.md](../TYPE_TAGS.md)).

Datetime **motor** (format, epoch, offset): [date.md](./date.md). **`json.parse*`** leaves datetime fields as **STRING** — use **`str.to_*`** or **`date.*`** explicitly.

#### BOOL tokens (for `to_bool` / `io.in_bool`)

Single token after trim, ASCII case-insensitive:

| true | false |
|------|-------|
| `true`, `t`, `yes`, `y`, `on`, `1` | `false`, `f`, `no`, `n`, `off`, `0` |

```text
#main
  str.to_num('42') -> n
  str.to_bool('yes') -> ok
  io.outln(n)
  io.outln(ok)
  OK
```

### Length and repetition

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `len(s)` | 1 STRING | NUMBER | **`str.len.type`** |
| `repeat(s, n)` | STRING, non-negative **whole** NUMBER | STRING | **`str.repeat.type`** / **`.args`** / **`.size`** / **`pool.full`** |

```text
#main
  str.repeat('ab', 3) -> s
  io.outln(s)
  OK
```

### Concatenation and slicing

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `concat(s1, s2, …)` | 1 or more STRINGs | STRING | **`str.concat.type`** / **`.args`** / **`.size`** / **`pool.full`** |

There is no separate fixed argument-count limit; the expression must still fit the source/compiler representation.

**Sugar — spaced `.` (STRING only):** in assignment / `->` RHS and native argument expressions, a dot **surrounded by whitespace** concatenates STRINGs (same output-size and type rules as **`str.concat`**):

```text
msg = 'Hello ' . name . '!'
io.outln('a' . 'b')
```

`obj.field` (no spaces around `.`) remains **object field access**, not concatenation. Use **`str.concat`** when you prefer an explicit call.

| `slice(s, start, end)` | STRING, int, int | STRING | **`str.slice.type`** / **`.args`** / **`.range`** |

**`str.slice`** replaces the removed VM helper **`__slice__(s, start, len)`**. Migration:

| Old (removed) | New |
|---------------|-----|
| `__slice__(s, start, len)` | `str.slice(s, start, start + len)` |

Example — indices **`1..4`** on `'hello'` → `'ell'`:

```text
#main
  str.slice('hello', 1, 4) -> s
  io.outln(s)
  OK
```

Long body via **`__ref__`** (test/bootstrap only):

```text
body = __ref__('....long....')
head = str.slice(body, 0, 4)
```

### Search and predicates

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `index_of(haystack, needle)` | 2 STRINGs | NUMBER | **`str.index_of`** — arg not STRING (success returns index or **−1**) |
| `contains(haystack, needle)` | 2 STRINGs | BOOL | **`str.contains`** — arg not STRING |
| `starts_with(s, prefix)` | 2 STRINGs | BOOL | **`str.starts_with`** — arg not STRING |
| `ends_with(s, suffix)` | 2 STRINGs | BOOL | **`str.ends_with`** — arg not STRING |

```text
#main
  str.index_of('banana', 'ana') -> i
  str.contains('banana', 'xyz') -> no
  str.starts_with('banana', 'ban') -> yes
  str.ends_with('banana', 'na') -> yes2
  io.outln(i)
  io.outln(no)
  io.outln(yes)
  io.outln(yes2)
  OK
```

### Trim and case (ASCII)

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `trim(s)` | 1 STRING | STRING | **`str.trim`** — arg not STRING |
| `lower(s)` | 1 STRING | STRING | **`str.lower`** — arg not STRING |
| `upper(s)` | 1 STRING | STRING | **`str.upper`** — arg not STRING |

Non-ASCII code points are copied unchanged.

### Split and join

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `split(s, sep)` | 2 STRINGs | LIST | **`str.split.type`** / **`.args`** / **`.sep`** / **`list.elems`** |
| `join(sep, list)` | STRING, LIST | STRING | **`str.join.type`** / **`.elem`** / **`.size`** / **`pool.full`** |

Requires optional **`list`** only if you bind the LIST for further work; **`split`** returns a LIST without a `use native list` line when you only pass it to **`join`** in one expression chain — but typical style declares **`list`**:

```text
use native list with L

#main
  str.split('a,b,c', ',') -> xs
  L.len(xs) -> n
  str.join('-', xs) -> s
  io.outln(n)
  io.outln(s)
  OK
```

Trailing empty segments: if **`s`** ends with **`sep`**, the final part after the last separator is included (may be empty STRING).

### Replace

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `replace(s, old, new)` | 3 STRINGs | STRING | **`str.replace`** — bad types, empty **`old`**, or output too large |
| `replace_all(s, old, new)` | 3 STRINGs | STRING | **`str.replace_all`** — same as **`replace`** |

```text
#main
  str.replace('foo bar foo', 'foo', 'baz') -> once
  str.replace_all('foo bar foo', 'foo', 'baz') -> all
  io.outln(once)
  io.outln(all)
  OK
```

## Limits (summary)

| Limit | Value | Applies to |
|-------|-------|------------|
| INLINE STRING | 127 bytes | Automatic choice in `emit` |
| `concat` parts | No module-specific cap | Bounded by source/compiler expression representation |
| `split` parts | 1024 | **`FLAT_LIST_MAX_ELEMS`** |
| Output size | **`FLAT_POOL_MAX_CHUNK`** (16 MiB) | **`concat`** (including spaced-dot sugar), **`repeat`**, **`join`**, **`replace_*`** |
| Slice indices | **`0 … len`** | **`str.slice`** only non-negative |

See [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) for pool and REF details.

## Related helpers

| Helper | Status |
|--------|--------|
| **`__ref__('…')`** | Still available for tests / long literals in pool |
| **`__slice__(…)`** | **Removed** — use **`str.slice`** |

## Source layout

| File | Role |
|------|------|
| `src/lib/mod_str.c` | All `str.*` handlers |
| `src/lib/native_dispatch.c` | `OP_NATIVE` routing |
| `src/lib/native_registry.c` | Name table |
| `include/flat_native.h` | IDs `FLAT_NATIVE_STR_*` |

## Tests

Under **`test/cases/str/`** (len, repeat, concat, slice, search, trim, split/join, case, replace, conversions, dynamic argument counts and numeric boundaries). See also **`test/cases/values/001_long_ref`** for **`str.slice`** on REF.

## Byte-oriented behavior and edge cases

FlatL STRING operations in this module are **byte-oriented**, not Unicode-code-point-oriented:

- `len` returns the number of bytes, not the number of UTF-8 characters.
- `slice(s, start, end)` uses zero-based byte offsets and a half-open interval `[start, end)`. Both offsets must be non-negative; `end` may equal the byte length.
- `index_of` returns a byte offset or `-1`. `contains`, `starts_with`, and `ends_with` compare byte sequences.
- `lower` and `upper` transform ASCII letters only. Non-ASCII bytes are copied unchanged; these functions do not perform Unicode case folding.
- `trim` removes bytes recognized as whitespace by the runtime's C `isspace` helper from both ends; it does not normalize interior whitespace.

`split(s, sep)` treats `sep` as a literal byte sequence, not a regular expression. It preserves empty fields: leading, adjacent, and trailing separators produce empty STRING elements. An empty separator is rejected. Splitting an empty source string produces a one-element LIST containing an empty STRING. `join(sep, list)` requires every list element to be STRING; it does not stringify NUMBER, BOOL, OBJECT, or nested LIST values. Joining an empty list returns an empty STRING.

`replace` replaces the first non-overlapping occurrence. `replace_all` continues from the end of each matched source segment, so matches do not overlap. Both reject an empty `old` string. For example, replacing `aa` in `aaa` globally produces `xa`, not `xxa`.

## Conversion details

`to_num` trims surrounding whitespace and uses the runtime numeric parser. If a numeric result type tag is supplied, parsing is performed against that target numeric slot type and its range/format rules. `to_bool` accepts the documented ASCII tokens after trimming and case folding; other text is an error.

`from_num` accepts only finite NUMBER values and a whole-number decimal count from 0 through 15. It rounds half away from zero before formatting. The decimal separator is always `.`; the optional grouping separator must be either empty (disabled) or exactly one byte. The optional `trim` format tag removes trailing fractional zeroes and then the decimal point if no fractional digits remain.

## Worked example — byte offsets and preserved empty fields

```text
use native list with L

#main
  str.len('Aé') -> bytes
  str.slice('Aé', 1, 3) -> part
  str.split(',a,,b,', ',') -> fields
  L.len(fields) -> count
  str.join('|', fields) -> joined
  io.outln(bytes)
  io.outln(part)
  io.outln(count)
  io.outln(joined)
  OK
```

Assuming the source file is UTF-8, `Aé` occupies three bytes. The slice selects the two UTF-8 bytes for `é`; the split result has five elements, including the empty first, middle, and final fields.
