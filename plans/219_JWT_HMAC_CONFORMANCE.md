# 219 — JWT HMAC Algorithm Conformance and Key-Length Hardening

## Context

JWT already routes HS256/HS384/HS512 through FlatL's shared `flat_hash_hmac()`
implementation. This stage does not introduce a second HMAC provider or move
HMAC into TF-PSA-Crypto. TF-PSA-Crypto remains the RSA provider only, as agreed
in plan 215.

## Stage 791 — HMAC known-answer and key-boundary coverage

- Add fixed, independently generated compact-JWT known-answer vectors for
  HS256, HS384 and HS512.
- Assert both `jwt.verify()` against the fixed vectors and `jwt.sign()` equality
  with the exact compact token.
- Exercise the exact minimum key lengths: 32 bytes for HS256, 48 for HS384 and
  64 for HS512.
- Exercise keys longer than the corresponding HMAC block size (64 bytes for
  SHA-256; 128 bytes for SHA-384/SHA-512), validating the HMAC key pre-hashing
  path.
- Reject verification with incorrect keys and cross-algorithm policy.
- Keep the implementation and API unchanged unless a known-answer test exposes
  a defect; retain constant-time signature comparison.

## Files

- `test/cases/jwt/006_hs_known_vectors/case.toml`
- `test/cases/jwt/006_hs_known_vectors/program.fl`
- `doc_src/natives/jwt.md`

## Focused validation

- `make tools run_tests jwt=1 -j2`: PASS.
- `bin/run_tests jwt -v -e`: 6/6 PASS.
- `bin/run_tests jwt --flatl -v -e`: 6/6 PASS.

The full test suite was not run. Emscripten is not installed in this execution
environment, so this stage does not claim a real WASM build or runtime result.

## Next gate

Continue with the explicit Emscripten JWT smoke and Native↔WASM interoperability
validation listed in plan 215. Run `make fleditor-wasm-jwt-smoke` and
`make fleditor-wasm-jwt-interop` in an Emscripten-enabled environment. The
current source already supports HMAC; the next cross-platform gate is to prove
that the same HS and RS JWT implementation is built and behaves consistently
in the browser runtime.
