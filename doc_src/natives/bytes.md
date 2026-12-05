# Native module `bytes`

Binary-safe byte-buffer operations for reading, writing, combining and slicing binary data. The module uses FlatL STRING values as byte buffers; strings may contain `0x00` and are not treated as NUL-terminated text.

Declare before use:

```flat
use native bytes
```

The module is embedded by default. Disable it with `make rebuild bytes=0` (and `bytes=0` for WASM builds).

**Availability:** native ✅ · WASM ✅. Matrix: [README.md § WASM](./README.md#wasm-availability).

## Functions overview

| Function | Signature | Returns | Description |
|---|---|---|---|
| `bytes.read` | `bytes.read(data, offset ; format)` | NUMBER or STRING | Decode a typed value from a byte offset |
| `bytes.write` | `bytes.write(value ; format)` | STRING | Encode a number or fixed-width string into bytes |
| `bytes.concat` | `bytes.concat(a, b)` | STRING | Concatenate two byte buffers |
| `bytes.slice` | `bytes.slice(data, offset, length)` | STRING | Extract a byte range |
| `bytes.len` | `bytes.len(data)` | NUMBER | Return buffer length in bytes |
| `bytes.writeStr` | `bytes.writeStr(data)` | STRING | Copy a STRING’s bytes as a buffer (variable length; no `;` tag) |

## Error and capacity summary

| Function | Important failure reasons |
|---|---|
| `bytes.read` | `bytes.read.args`, `.format`, `.data`, `.offset`, `.range`, `bytes.memory`, `bytes.size` |
| `bytes.write` | `bytes.write.args`, `.range`, `.length`, `bytes.memory`, `bytes.size` |
| `bytes.writeStr` | `bytes.writeStr.args`, `bytes.memory`, `bytes.size` |
| `bytes.concat` | `bytes.concat.args`, `bytes.memory`, `bytes.size` |
| `bytes.slice` | `bytes.slice.range`, `bytes.memory`, `bytes.size` |
| `bytes.len` | `bytes.len.args` |

`bytes.memory` indicates that the STRING pool could not allocate the result; `bytes.size` means the result would exceed the 16 MiB per-operation limit.

## Binary formats

The format is supplied in the native tag section after `;`:

```flat
bytes.read(data, 4; 'u16 be') -> version
bytes.write(12345; 'u32') -> encoded
```

Supported numeric formats:

| Format | Size | Meaning |
|---|---:|---|
| `u8`, `u16`, `u32`, `u64` | 1, 2, 4, 8 bytes | Unsigned integer |
| `s8`, `s16`, `s32`, `s64` | 1, 2, 4, 8 bytes | Signed two's-complement integer |
| `f32`, `f64` | 4, 8 bytes | IEEE-754 floating point |
| `tX` | X bytes | Fixed-width STRING byte field |

For numeric formats, endianness may be `le` or `be`. It defaults to `le`. Endianness is not applicable to `u8`, `s8`, or `tX`.

`tX` means exactly X bytes, not X Unicode characters. `X` must be between 1 and **8192**. No NUL terminator or padding is added. `bytes.write` requires the input string to contain exactly X bytes; `bytes.read` requires X bytes to be available. The string bytes are preserved as-is; UTF-8 validity is not checked. All byte offsets and lengths are byte counts, so a multibyte UTF-8 character may be split by a slice.

## `bytes.read(data, offset ; format)`

Reads one value starting at a zero-based byte offset. Numeric values are returned using the corresponding FlatL numeric storage type, preserving full-width `u64` and `s64` values. `tX` returns a STRING containing exactly X bytes.

```flat
use native bytes

#main
  raw = bytes.write(4660; 'u16 be')
  value = bytes.read(raw, 0; 'u16 be')
  value == 4660
  OK
```

The function panics with `bytes.read.args` for invalid argument count, `bytes.read.format` for an invalid format tag, `bytes.read.data` for a non-STRING buffer, `bytes.read.offset` for an invalid offset, and `bytes.read.range` when the requested bytes are not available. Offsets must be finite, non-negative whole numbers no greater than the exactly representable integer limit (`2^53 - 1`). A `tX` read returns exactly X bytes; it never returns a partial field.

## `bytes.write(value ; format)`

Encodes one value into a new byte buffer. Integer values are range-checked; values are never silently truncated. Signed integers use two's-complement representation. Floating-point values use IEEE-754 binary32/binary64 representation. Finite decimal values are rounded to the selected representation; NaN and infinity are rejected.

```flat
use native bytes

#main
  header = bytes.write(12345; 'u32 be')
  temperature = bytes.write(21.5; 'f32 le')
  name = bytes.write('FlatL'; 't5')
  OK
```

The function panics with `bytes.write.args` for invalid arguments/formats, `bytes.write.range` for an out-of-range or incompatible numeric value, and `bytes.write.length` when a `tX` string does not contain exactly X bytes. Integer formats require an integral value in the selected signed/unsigned range; values are not truncated or wrapped. `f32` / `f64` writes reject NaN and infinity; `f32` conversion rounds to binary32 precision.

## `bytes.writeStr(data)`

Copies the **byte contents** of a STRING into a new buffer. The output length is **`bytes.len(data)`** — no fixed `tN` tag and no runtime tag assembly (`'t' + str.from_num(...)`).

Use this for variable-length payloads (JSON, text blobs). Keep **`bytes.write(...; 'tN')`** for fixed-width fields in file/protocol headers.

| Panic (no modifier) | When |
|---------------------|------|
| **`bytes.writeStr.args`** | Argument is not a STRING (or parse error) |
| **`bytes.size`** | Length &gt; 16 MiB |
| **`bytes.memory`** | Pool allocation failed |

```flat
use native bytes

#main
  payload = bytes.writeStr(json_body)
  payload_size = bytes.write(bytes.len(json_body); 'u32 be')
  OK
```

## `bytes.concat(a, b)`

Returns a new buffer containing all bytes from `a`, followed by all bytes from `b`.

```flat
use native bytes

#main
  magic = bytes.write('FLAT'; 't4')
  version = bytes.write(1; 'u16 le')
  header = bytes.concat(magic, version)
  bytes.len(header) == 6
  OK
```

Invalid arguments or a result larger than the supported 16 MiB buffer limit panic with `bytes.concat.args` or `bytes.size`.

## `bytes.slice(data, offset, length)`

Returns a new buffer containing `length` bytes starting at the zero-based `offset`.

```flat
use native bytes

#main
  data = bytes.write('FLATDATA'; 't8')
  magic = bytes.slice(data, 0, 4)
  magic == 'FLAT'
  OK
```

Negative, non-integer, non-finite, or out-of-range offsets/lengths panic with `bytes.slice.range`. Each index must be exactly representable as a whole NUMBER (at most `2^53 - 1`), and the requested range must fit entirely inside the source buffer. The resulting buffer is limited to 16 MiB.

## `bytes.len(data)`

Returns the number of bytes, not the number of UTF-8 characters.

```flat
use native bytes

#main
  data = bytes.write('FlatL'; 't5')
  bytes.len(data) == 5
  OK
```

## Complete example: write a binary file and read it back

The following example writes a small binary header and payload, then opens the file again and decodes its fields. `file.writeBytes` is used so the buffer is written without text formatting.

```flat
use native bytes

#main
  magic = bytes.write('FLAT'; 't4')
  version = bytes.write(1; 'u16 le')
  payload_size = bytes.write(3; 'u32 be')
  payload = bytes.writeStr('ABC')
  first = bytes.concat(magic, version)
  second = bytes.concat(payload_size, payload)
  file_data = bytes.concat(first, second)

  fp = file.createCtx('sample.bin')
  file.writeBytes(fp, file_data)
  file.close(fp)

  fp = file.readCtx('sample.bin')
  loaded = file.read(fp)
  file.close(fp)

  read_magic = bytes.read(loaded, 0; 't4')
  read_version = bytes.read(loaded, 4; 'u16 le')
  read_size = bytes.read(loaded, 6; 'u32 be')
  read_payload = bytes.slice(loaded, 10, read_size)

  read_magic == 'FLAT'
  read_version == 1
  read_payload == 'ABC'
  io.outln('binary file roundtrip ok')
  OK
```

## Safety and limits

- Every STRING is treated as a byte buffer; embedded `0x00` bytes are preserved.
- Each STRING result produced by this module is limited to **16 MiB**; exceeding this limit reports `bytes.size`.
- Fixed-width `tX` formats are limited to **8192 bytes**.
- All offsets and lengths are zero-based byte counts and must be non-negative, finite, exactly representable integers (maximum `2^53 - 1`).
- Reads never return partial values: insufficient input is an error.
- Integer writes reject overflow and incompatible numeric values.
- Fixed-width strings must match the requested byte length exactly.
- `bytes.read` / `bytes.write` accept one format tag. For numeric types, at most one endianness token is allowed.
