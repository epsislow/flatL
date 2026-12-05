# Native module `enc`

Encode / decode **binary STRING** payloads with a named scheme. **Optional** — declare before use:

```text
use native enc
```

**Availability:** native ✅ · WASM ✅ (same C). Toggle: `enc=0`. Matrix: [README.md § WASM](./README.md#wasm-availability).

Input and output are **STRING** (binary-safe, same contract as `file.read` / `writeBytes`). Typed slots (`tN`) work as usual. Compile-time blob literals (`^…^hex|bin|oct|b32|b64`) stay in core and do **not** require this module; use `enc.decode` / `enc.encode` for runtime data.

`http.basic` / form encoding continue to use the shared C helper (`flat_enc`) and do **not** need `use native enc`.

Recoverable failures → **PANIC** with reason **`enc.<fn>…`** unless the line has **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

## Functions

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `enc.encode(scheme, data)` | STRING (text for the scheme) | **`enc.encode.args`**, **`enc.encode.scheme`**, **`enc.encode.memory`**, or scheme-specific |
| `enc.decode(scheme, data)` | STRING (raw bytes) | **`enc.decode.args`**, **`enc.decode.scheme`**, **`enc.decode.memory`**, **`enc.decode.percent`**, or lit decode reasons |

`scheme` must be a non-empty, case-sensitive STRING without embedded NUL. Scheme names are matched exactly (lowercase names shown below); they are not trimmed or case-folded. The data argument is binary-safe for encoding. For decoding, the textual input is passed to the selected decoder as bytes; schemes with textual alphabets reject invalid characters or malformed escapes.

### `enc.encode(scheme, data)`

Converts the raw bytes in `data` to the textual representation selected by
`scheme`. The input is treated as binary bytes, not as Unicode code points.
The output is a STRING suitable for text transport or display.

```flat
enc.encode('hex', 'ABC') -> hexText   -- "414243"
enc.encode('base64', 'ABC') -> b64Text -- "QUJD"
```

### `enc.decode(scheme, data)`

Parses the textual representation in `data` and returns the decoded raw bytes
as a binary-safe STRING. Invalid alphabets, padding or percent escapes are
reported by scheme-specific decode diagnostics. URL form decoding treats `+`
as a space; URL component decoding does not.

```flat
enc.decode('hex', '414243') -> raw
raw == 'ABC'
enc.decode('urlform', 'a+b%2Bc') -> formValue
formValue == 'a b+c'
```

### Schemes

| Scheme | Encode | Decode notes |
|--------|--------|--------------|
| `hex` | lowercase hex digits | same alphabet as `^…^hex` |
| `bin` | 8 bits per byte, MSB first | same as `^…^bin` |
| `oct` | 3 octal digits per byte | same as `^…^oct` |
| `b32` | base32hex + `=` padding | same as `^…^b32` |
| `b64` / `base64` | standard Base64 + `=` padding | same as `^…^b64` |
| `base64url` | Base64url (`-`/`_`), no `=` in output | accepts unpadded / `-_` input |
| `urlform` | `application/x-www-form-urlencoded` (`+` for space) | `+` → space; `%HH` |
| `urlcomp` | RFC 3986 component (`%20` for space) | `%HH` only (no `+`) |

### URL encoding details

`urlform` leaves ASCII letters, digits, `-`, `_`, `.`, and `*` unchanged; spaces become `+`; other bytes are emitted as uppercase `%HH`. `urlcomp` leaves ASCII letters, digits, `-`, `_`, `.`, and `~` unchanged; spaces become `%20`; other bytes are emitted as uppercase `%HH`. Decoding requires complete valid `%HH` escapes. Only `urlform` maps `+` to a space; `urlcomp` treats `+` as a literal plus byte.

### Round-trip

```text
use native enc

#main
  enc.encode('hex', 'ABC') -> h
  h == '414243'
  enc.decode('hex', h) -> raw
  raw == 'ABC'
  enc.encode('base64', 'ABC') -> b
  b == 'QUJD'
  enc.decode('b64', b) == 'ABC'
  io.outln('ok')
  OK
```

### With blob literals

```text
use native enc

#main
  buf = ^414243^hex
  enc.encode('hex', buf) == '414243'
  enc.decode('hex', '4869') == 'Hi'
  OK
```

## Related

- Build toggle: `make … enc=0` → `-DFLAT_WITH_ENC=0` (helper `flat_enc` remains for `http`)
- Blob literals: [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md)
- Implementation: `src/lib/mod_enc.c`, `src/common/flat_enc.c`
