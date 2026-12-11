# Native module `jwt`

JSON Web Tokens with one public API on Native and WASM. RSA signing and verification use the same provider on both platforms. `make fleditor-wasm-jwt-smoke` runs a focused WASM-local RSA smoke; `make fleditor-wasm-jwt-interop` checks interoperability in both directions (Native → WASM and WASM → Native) for RS256/384/512. `fleditor-wasm-jwt-smoke` requires Emscripten and Node; the interoperability target also builds the Native `flatl` and test runner. Declare before use:

```text
use native jwt
```

**Supported algorithms:** HS256, HS384, HS512, RS256, RS384 and RS512. HMAC uses FlatL's existing SHA/HMAC implementation. RSA uses the vendored TF-PSA-Crypto 1.3.0 provider; it does not enable TLS, X.509, OpenSSL, or the Mbed TLS TLS stack. The module requires `hash` and `enc`. Build toggle: `make jwt=0`.

## Functions

| Call | Returns | Description |
|---|---|---|
| `jwt.sign(claims, key, options)` | STRING | Signs an OBJECT claims value and returns compact JWT text. |
| `jwt.verify(token, key, options)` | BOOLEAN | Verifies the signature and validates registered claims against the supplied policy. Invalid tokens or claims return `false`. |
| `jwt.decode(token)` | OBJECT | Decodes without verifying; returns `{header, claims}`. Treat both as untrusted. |
| `jwt.header(token)` | OBJECT | Decodes the protected header without verifying. |
| `jwt.claims(token)` | OBJECT | Decodes the claims without verifying. |

## Signing and verification options

`options` is an OBJECT. `alg` is mandatory for both signing and verification and must be one of `HS256`, `HS384`, `HS512`, `RS256`, `RS384` or `RS512`. The verifier never chooses its policy from the token's `alg` field. `none`, RSA-PSS and other algorithms are not supported.

The RSA algorithms use RSASSA-PKCS1-v1_5, with SHA-256, SHA-384 or SHA-512 respectively. They do not use RSA-PSS.

The following optional verification settings are supported:

| Option | Type | Meaning |
|---|---|---|
| `leeway` | NUMBER | Clock-skew tolerance in seconds for `exp`, `nbf` and future `iat`. Defaults to `0`; range is `0..86400`. |
| `issuer` | STRING | Require the token's `iss` claim to equal this value. |
| `audience` | STRING | Require this value to match `aud`. The claim must be a non-empty STRING or a non-empty LIST containing only non-empty STRING values. |
| `subject` | STRING | Require the token's `sub` claim to equal this value. |
| `require` | LIST of STRING | Require each named claim to be present. It does not impose a type or semantic check on claims other than the registered claims described below. |

## Registered claim validation

When present, the following NumericDate claims must be NUMBER values expressed in Unix seconds:

- `exp`: token is rejected when current time is greater than or equal to `exp + leeway`.
- `nbf`: token is rejected while current time plus leeway is earlier than `nbf`.
- `iat`: token is rejected when it is later than current time plus leeway. This prevents accepting tokens with an issuance time in the future; it is not a maximum-token-age policy.

When present, `iss` and `sub` must be STRING values. `aud` must be a non-empty STRING or a non-empty LIST containing only non-empty STRING values. Empty strings, empty lists, mixed-type lists and lists containing an empty string are rejected, whether or not an expected `audience` is configured. If an expected `issuer`, `audience` or `subject` is supplied, the corresponding claim must exist and match. For an audience LIST, at least one entry must match.

Claims are optional unless named in `require` or checked through an expected-value option. `jwt.sign` does not automatically add or validate registered claims; validation is performed by `jwt.verify`.

## Key formats and requirements

- HMAC keys are binary-safe STRING values and must be at least the hash output size: 32 bytes for HS256, 48 for HS384 and 64 for HS512.
- RSA signing keys must be unencrypted PEM or DER private keys (PKCS#1 or PKCS#8).
- RSA verification accepts PEM or DER public keys (SubjectPublicKeyInfo or PKCS#1). An RSA private key may also be supplied for verification; its public component is used.
- RSA modulus size must be at least 2048 bits. The vendored FlatL configuration currently supports RSA keys up to 4096 bits.
- Certificates, encrypted private keys, RSA-PSS keys/algorithms and non-RSA key types are not accepted as RSA signing keys.

Do not use `hash.randomBytes()` for production key generation: it uses the VM's non-cryptographic RNG. Supply HMAC secrets and RSA keypairs from a secure external source. TF-PSA-Crypto obtains runtime entropy through a platform CSPRNG adapter: the operating system CSPRNG on Native and Web Crypto `crypto.getRandomValues()` on WASM. If a secure entropy source is unavailable, RSA operations fail closed.

## Examples

HMAC:

```flat
use native jwt
use native obj

#main
  str.repeat('k', 64) -> key
  date.now() -> issued
  date.add(issued, '+5m') -> expires
  {sub: 'user-42', iss: 'https://issuer.example', aud: ['api', 'web'], iat: issued, exp: expires} -> claims

  jwt.sign(claims, key, {alg: 'HS256'}) -> token
  jwt.verify(token, key, {alg: 'HS256', issuer: 'https://issuer.example', audience: 'api', subject: 'user-42', require: ['exp', 'iat']}) == true
  jwt.claims(token) -> decoded
  obj.get(decoded, 'sub') == 'user-42'
  io.outln('ok')
  OK
```

For a complete RSA example with a test-only keypair, see `examples/jwt/rs256_sign_verify.fl`. Never copy its embedded private key into production.

## Cryptographic backend

JWT serialization, registered-claim validation and the algorithm allowlist remain in the platform-neutral FlatL code. The provider boundary in `flat_jwt_crypto` routes HMAC to FlatL's existing implementation and RSA to TF-PSA-Crypto. The same source and public API are compiled for Native and WASM; no OpenSSL or TLS dependency is introduced by JWT. If the TF-PSA-Crypto RSA backend itself fails during initialization or an RSA signing/verification operation, the task-local external error API (`panicIsExt()`, `panicExtError()`, `panicExtErrCode()`) reports source `tf-psa-crypto`, a diagnostic message and the provider return code. Invalid keys rejected during input parsing, JWT policy/claim failures, and ordinary signature mismatches are not reported as external provider failures; `jwt.verify` continues to return `false` for an invalid signature. After building the browser runtime, run `make fleditor-wasm-jwt-smoke` to exercise RS256/384/512 and the Web Crypto entropy adapter within WASM. Run `make fleditor-wasm-jwt-interop` for bidirectional Native/WASM token verification.


## Native/WASM interoperability

The Native and WASM JWT implementations share the same serialization, algorithm
policy and cryptographic provider boundary. The focused interoperability test
uses identical claims and the same test-only RSA keypair; for each algorithm it
requires the compact token bytes produced by Native and WASM to be identical:

- Native signs RS256, RS384 and RS512 tokens; WASM verifies them.
- WASM signs RS256, RS384 and RS512 tokens; Native verifies them.
- Both receiving runtimes reject signatures modified in transit.

Run the test after building the browser runtime:

```sh
make fleditor-wasm-jwt-interop
```

This target requires GCC/Native build tools, Emscripten, CMake and Node.js. It
runs only the `jwt_interop` integration case; it does not run the full test
suite. The private key under `test/fixtures/jwt/` is public test material and
must never be used in production.

### HMAC conformance

The HS256/HS384/HS512 implementation uses FlatL's shared HMAC-SHA-256/384/512
implementation. The focused `jwt` suite includes fixed known-answer compact-token
vectors for all three algorithms, checks signing against those vectors, verifies
exact minimum key lengths (32/48/64 bytes), and covers keys longer than each
algorithm's HMAC block size to exercise the required key pre-hashing step. Run
both VM and Native variants with `bin/run_tests jwt -v -e` and
`bin/run_tests jwt --flatl -v -e`.
