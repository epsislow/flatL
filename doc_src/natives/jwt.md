# Native module `jwt`

JSON Web Tokens with an identical API on Native and WASM. Declare before use:

```text
use native jwt
```

**Supported algorithms:** HS256, HS384 and HS512. JWT uses the bundled FlatL SHA/HMAC implementation and Base64URL encoder; it does not add OpenSSL to the WASM build. The module requires `hash` and `enc`. Build toggle: `make jwt=0`.

## Functions

| Call | Returns | Description |
|---|---|---|
| `jwt.sign(claims, key, options)` | STRING | Signs an OBJECT claims value and returns compact JWT text. |
| `jwt.verify(token, key, options)` | BOOLEAN | Verifies the MAC and validates registered claims against the supplied policy. Invalid tokens or claims return `false`. |
| `jwt.decode(token)` | OBJECT | Decodes without verifying; returns `{header, claims}`. Treat both as untrusted. |
| `jwt.header(token)` | OBJECT | Decodes the protected header without verifying. |
| `jwt.claims(token)` | OBJECT | Decodes the claims without verifying. |

## Signing and verification options

`options` is an OBJECT. `alg` is mandatory for both signing and verification and must be one of `HS256`, `HS384` or `HS512`. The verifier never chooses its policy from the token's `alg` field. `none`, RSA and other algorithms are not supported in this stage. Signing and verification are routed through the platform-neutral `flat_jwt_crypto` backend; this keeps JWT serialization independent from the cryptographic provider and is shared by Native and WASM.

The following optional verification settings are supported:

| Option | Type | Meaning |
|---|---|---|
| `leeway` | NUMBER | Clock-skew tolerance in seconds for `exp`, `nbf` and future `iat`. Defaults to `0`; range is `0..86400`. |
| `issuer` | STRING | Require the token's `iss` claim to equal this value. |
| `audience` | STRING | Require this value to match `aud`. The claim may be a STRING or a LIST of STRING values. |
| `subject` | STRING | Require the token's `sub` claim to equal this value. |
| `require` | LIST of STRING | Require each named claim to be present. It does not impose a type or semantic check on claims other than the registered claims described below. |

## Registered claim validation

When present, the following NumericDate claims must be NUMBER values expressed in Unix seconds:

- `exp`: token is rejected when current time is greater than or equal to `exp + leeway`.
- `nbf`: token is rejected while current time plus leeway is earlier than `nbf`.
- `iat`: token is rejected when it is later than current time plus leeway. This prevents accepting tokens with an issuance time in the future; it is not a maximum-token-age policy.

When present, `iss` and `sub` must be STRING values. `aud` must be a non-empty STRING or a non-empty LIST containing only STRING values. If an expected `issuer`, `audience` or `subject` is supplied, the corresponding claim must exist and match. For an audience LIST, at least one entry must match.

Claims are optional unless named in `require` or checked through an expected-value option. `jwt.sign` does not automatically add or validate registered claims; validation is performed by `jwt.verify`.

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

Keys must be at least the hash output size: 32 bytes for HS256, 48 for HS384 and 64 for HS512. Keys are binary-safe STRING values. Do not use `hash.randomBytes()` for key generation: it uses the VM's non-cryptographic RNG. Supply keys from a secure external source.

`jwt.verify` authenticates the compact serialization before accepting its claims. `jwt.decode`, `jwt.header` and `jwt.claims` do not authenticate the token and their results must be treated as untrusted input.


## Cryptographic backend status

The shared backend currently implements HS256/HS384/HS512 through FlatL's existing `flat_hash_hmac()` implementation. RSA algorithms are deliberately rejected until a portable RSA provider is vendored and enabled in both native and Emscripten builds. The backend does not depend on TLS or OpenSSL.
