# Native module `hash`

Digests and non-cryptographic random bytes. **Optional** — declare before use:

```text
use native hash
```

**Not** a full crypto suite: no TLS, AES, asymmetric signatures, or password KDF. HMAC is available with SHA-256/384/512. MD5 / SHA-1 are for **legacy / checksum** compatibility only.

Input data is **STRING** (binary-safe, same contract as `enc` / `file.read`). Digest output is a **lowercase hex STRING**.

Build toggle: `make … hash=0` → `-DFLAT_WITH_HASH=0`. Primitives live in `external/hash/` (WjCryptLib public-domain subset); SHA-384 via FlatL wrapper on SHA-512.

**Availability:** native ✅ · WASM ✅ (same C in `external/hash/`). Matrix: [README.md § WASM](./README.md#wasm-availability).

Recoverable failures → **PANIC** **`hash.<fn>…`** unless **`?`** / **`~`**.

## Functions

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `hash.digest(algo, data)` | STRING (hex lowercase) | **`hash.digest.args`**, **`hash.digest.algo`**, **`hash.memory`** |
| `hash.hmac(algo, key, data)` | STRING (hex lowercase) | **`hash.hmac.args`**, **`hash.hmac.algo`**, **`hash.hmac.size`**, **`hash.hmac.digest`**, **`hash.memory`** |
| `hash.randomBytes(n)` | STRING (raw `n` bytes) | **`hash.randomBytes.args`** if `n` not integer in **1…8192**; **`hash.memory`** |

### `hash.digest(algo, data)`

Computes a digest over the exact bytes in `data` and returns lowercase
hexadecimal text. The input is a STRING and is binary-safe; it is not decoded
according to a text encoding before hashing. `algo` is one of the names in the
algorithm table below. Unknown algorithms fail with `hash.digest.algo`.

```flat
use native hash

hash.digest('sha256', 'abc') -> checksum
io.outln(checksum)
```

### `hash.hmac(algo, key, data)`

Computes an HMAC over the exact bytes in `data`, using `key`, and returns the
MAC as lowercase hexadecimal text. Both `key` and `data` are binary-safe
STRING values. Supported algorithms are `sha256`, `sha384`, and `sha512`;
MD5 and SHA-1 are deliberately not accepted for HMAC. Unknown or unsupported
algorithms fail with `hash.hmac.algo`.

```flat
use native hash

hash.hmac('sha256', 'Jefe', 'what do ya want for nothing?') -> mac
io.outln(mac)
```

The HMAC implementation is shared C code built on the same bundled SHA
primitives as `hash.digest`, so the API is available on both Native and WASM.
This function computes a MAC; it does not provide key generation, key
storage, or signature verification policy.

### Algorithms (`algo`)

| Name | Digest hex length |
|------|-------------------|
| `md5` | 32 |
| `sha1` | 40 |
| `sha256` | 64 |
| `sha384` | 96 |
| `sha512` | 128 |

No per-algo aliases (`hash.md5` etc.) in H1 — use `digest`.

### `hash.randomBytes(n)`

Returns a STRING containing exactly `n` raw bytes (not hexadecimal text).
`n` must be a whole NUMBER from `1` through `8192`. Use `str.len()` to check
the byte count; use `enc.encode('hex', bytes)` only when a printable
representation is needed.

The function uses the VM-shared `flat_rng`, also used by `math.random()` and
`math.seed()`. It is deterministic when the VM RNG is seeded and is **not** a
cryptographically secure random-number generator. Do not use it for keys,
password-reset tokens or security nonces.

```flat
use native hash
use native str

hash.randomBytes(16) -> bytes
str.len(bytes) -> byteCount
io.outln(byteCount)
```

### Examples

```text
use native hash

#main
  hash.digest('sha256', 'abc') -> h
  h == 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
  hash.hmac('sha256', 'Jefe', 'what do ya want for nothing?') -> mac
  mac == '5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843'
  hash.randomBytes(16) -> b
  str.len(b) == 16
  io.outln('ok')
  OK
```

`hash.randomBytes` uses the VM-shared **`flat_rng`** (same per-VM RNG as `math.random` and `math.seed`). It does **not** require `use native math`. Not suitable as a CSPRNG.

## Related

- Implementation: `src/lib/mod_hash.c`, `src/common/flat_hash.c`, `external/hash/`
- RNG: `include/flat_rng.h`
