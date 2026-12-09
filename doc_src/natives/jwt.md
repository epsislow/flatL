# Native module `jwt`

JSON Web Tokens with an identical API on Native and WASM. Declare before use:

```text
use native jwt
```

**Stage 1 algorithm support:** HS256, HS384 and HS512. JWT uses the bundled FlatL SHA/HMAC implementation and Base64URL encoder; it does not add OpenSSL to the WASM build. The module requires `hash` and `enc`. Build toggle: `make jwt=0`.

## Functions

| Call | Returns | Description |
|---|---|---|
| `jwt.sign(claims, key, options)` | STRING | Signs an OBJECT claims value and returns compact JWT text. |
| `jwt.verify(token, key, options)` | BOOLEAN | Verifies the signature against the explicitly allowed `options.alg`. Invalid tokens return `false`. |
| `jwt.decode(token)` | OBJECT | Decodes without verifying; returns `{header, claims}`. Treat both as untrusted. |
| `jwt.header(token)` | OBJECT | Decodes the protected header without verifying. |
| `jwt.claims(token)` | OBJECT | Decodes the claims without verifying. |

`options` is an OBJECT containing `alg`: `HS256`, `HS384` or `HS512`. The algorithm must be explicit for both signing and verification. The verifier never chooses its policy from the token's `alg` field. `none`, RSA and other algorithms are not supported in this stage.

```flat
use native jwt
use native obj

#main
  str.repeat('k', 64) -> key
  {sub: 'user-42', role: 'admin'} -> claims
  jwt.sign(claims, key, {alg: 'HS256'}) -> token
  jwt.verify(token, key, {alg: 'HS256'}) == true
  jwt.claims(token) -> decoded
  obj.get(decoded, 'sub') == 'user-42'
  io.outln('ok')
  OK
```

Keys must be at least the hash output size: 32 bytes for HS256, 48 for HS384 and 64 for HS512. Keys are binary-safe STRING values. Do not use `hash.randomBytes()` for key generation: it uses the VM's non-cryptographic RNG. Supply keys from a secure external source.

`jwt.verify` currently verifies the compact serialization and MAC only. It does not yet enforce registered claim semantics (`exp`, `nbf`, `iss`, `aud`, etc.); that is a subsequent stage. `jwt.decode`, `jwt.header` and `jwt.claims` do not authenticate the token.
