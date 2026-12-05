# Native module `re`

PCRE2 regular expressions on **STRING** (byte-oriented; UTF flags off by default). **Optional** — declare before use:

```text
use native re
```

Backend: **PCRE2 8-bit**, **no JIT**. Default build bundles sources from `external/pcre2/` (`re_compile=1`). System library: `make … re=1 re_compile=0` (`pkg-config libpcre2-8` on Linux / MSYS2 UCRT64). Disable: `re=0`.

**Availability:** native ✅ · WASM ✅ (bundled PCRE2 required — `re_compile=1`). Matrix: [README.md § WASM](./README.md#wasm-availability).

Recoverable failures → **PANIC** **`re.<fn>…`** unless **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

## Limits (Re1)

| Limit | Value |
|-------|-------|
| Pattern length | **≤ 8192** octets (same max as `tN`) |
| Matches / replacements / split parts | **≤ 1024** per call |
| JIT | **off** |

## Functions

All arguments are STRING values. `pattern`, `subject`, and `replacement` are consumed as their stored bytes; they are not converted from Unicode code points. A pattern longer than 8192 bytes fails before matching. The PCRE2 engine is compiled with no UTF or UCP options, so character classes and offsets use the byte-oriented PCRE2 defaults.

| Call | Arguments | Returns | Notes / panic |
|------|-----------|---------|---------------|
| `re.test(pattern, subject)` | Pattern STRING, subject STRING | BOOL | `true` if any match exists anywhere; `false` only for no-match; malformed pattern, invalid arguments or limits panic |
| `re.match(pattern, subject)` | Pattern STRING, subject STRING | LIST of STRING | First PCRE2 match must begin at byte offset 0; otherwise **`.nomatch`** |
| `re.find(pattern, subject)` | Pattern STRING, subject STRING | LIST of STRING | First PCRE2 match anywhere; **`.nomatch`** if none |
| `re.replace(pattern, subject, replacement)` | Pattern, subject and replacement STRING | STRING | Replaces globally; no match returns the original subject unchanged |
| `re.split(pattern, subject)` | Pattern STRING, subject STRING | LIST of STRING | Splits on matches; no match returns a one-element list containing the subject |

Common panic details are `re.<function>.args`, `.pattern`, `.nomatch`, `.limit`, `.memory`, and operation-specific `.match` / `.repl` reasons. `re.test` returns `false` for no match rather than panicking. Invalid patterns panic for every operation. The maximum pattern length is 8192 bytes; replace/split are bounded to 1024 substitutions or split parts per call.

### Captures and match selection

`re.match` is not a general substring search: it performs the normal PCRE2 search, then accepts the result only when the first match starts at offset zero. It does not retry a later alternative after finding a match at a nonzero offset. Use `re.find` when a match may occur later in the subject.

### Captures (O11)

`match` / `find` return a **LIST**:

| Index | Content |
|-------|---------|
| `0` | Full match |
| `1..n` | Numbered groups; unused optional group → `""` |

Named groups are **not** exposed in Re1. The returned list is positional; retrieve captures with `list.get(list, index)`. An unmatched optional capture is represented by an empty STRING, so it is distinct from a missing list slot.

```text
use native re
use native list

#main
  re.match('(\d+)-(\d+)', '12-34') -> m
  io.outln(list.get(m, 0))
  io.outln(list.get(m, 1))
  io.outln(list.get(m, 2))
  OK
```

### Global replacement

`re.replace` uses PCRE2 substitution with global replacement enabled. Replacement tokens follow PCRE2 substitution syntax (for example `$1` for capture group 1); a reference to a capture that does not exist in the pattern is a replacement error. If the pattern has no match, the original subject is returned unchanged.

### Split edge cases

`re.split` returns the text before each delimiter match and the final remainder. Empty fields are preserved: a delimiter at the beginning, adjacent delimiters, or a delimiter at the end can produce empty STRING elements. An empty subject produces a one-element list containing an empty STRING. A zero-width delimiter is accepted; to prevent an infinite loop, the implementation advances by one byte when the zero-width match is at the current offset. Because this module is byte-oriented, that advance is a byte step, not a Unicode code-point step. The result is limited to 1024 parts.

### `re.test` / `re.find` / `re.replace` / `re.split`

```text
use native re
use native list

#main
  io.outln(re.test('abc', 'xxabc'))
  re.find('b+', 'aaabb') -> g
  io.outln(list.get(g, 0))
  io.outln(re.replace('a', 'banana', 'o'))
  re.split(',', 'a,b') -> parts
  io.outln(list.len(parts))
  OK
```

In FlatL string literals, write digit classes as `'\d+'` (a single backslash in source is kept as `\`).

## Related

- Build: `re` / `re_compile` (mirror of `dom` / `dom_compile`)
- Implementation: `src/lib/mod_re.c`, `src/lib/flat_re_pcre2.c`, `external/pcre2/`
