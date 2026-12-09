# 215 — JWT Crypto Provider Boundary and Portable RSA Backend

## Goal

Keep JWT serialization, registered-claim validation and algorithm policy independent from cryptographic implementations. The public `jwt.sign()` / `jwt.verify()` API is identical on Native and WASM.

## Stage 783 — provider boundary

- Added `include/flat_jwt_crypto.h` as the internal signature-provider contract.
- Added `src/common/flat_jwt_crypto.c`, shared by Native and WASM.
- Routed HS256/HS384/HS512 through FlatL's existing `flat_hash_hmac()` implementation.
- Kept constant-time HMAC comparison in the provider layer.
- RSA was explicitly unavailable until a portable provider could be integrated.

## Dependency decision

The initial Mbed TLS 4.1.2 integration proposal was superseded. FlatL uses **TF-PSA-Crypto 1.3.0 directly**, without the Mbed TLS TLS stack, TLS protocol implementation, X.509, OpenSSL, or TLS networking dependencies.

The vendored source is `external/tf-psa-crypto/`. The retained upstream CMake project is built as a static library for each target. The local configuration is `external/tf-psa-crypto/configs/flatl-jwt-config.h`; it enables RSA PKCS#1 v1.5 signing, SHA-256/384/512, PEM/DER key parsing and HMAC_DRBG. ML-DSA/PQCP and unused source assets are excluded from the vendored package.

## Stage 785 — TF-PSA-Crypto integration and RSA provider

- Vendor TF-PSA-Crypto 1.3.0 under `external/tf-psa-crypto/`.
- Build the dependency through its upstream CMake project with programs and tests disabled.
- Add Native Makefile integration and a separate Emscripten CMake build path.
- Add a platform CSPRNG adapter for the TF-PSA-Crypto entropy callback: OS random source on Native and Web Crypto `crypto.getRandomValues()` on WASM.
- Implement RSA PEM/DER parsing and RSASSA-PKCS1-v1_5 signing/verification for RS256, RS384 and RS512 in the shared provider.
- Enforce RSA key type and a minimum 2048-bit modulus. Current configured maximum is 4096 bits.
- Preserve the explicit algorithm allowlist; never infer verification policy from the untrusted JWT header.
- Keep HMAC on FlatL's existing hash implementation; TF-PSA-Crypto is used for RSA only.
- Update native JWT documentation and add an RSA example plus focused test cases.

### Stage 785 validation

- TF-PSA-Crypto 1.3.0 CMake configure/build with GCC: PASS; static archive is approximately 297 KB.
- `make flvm tls=0`: PASS; `make flatl tls=0`: PASS. This also confirms the JWT dependency does not require the existing FlatL TLS module.
- `bin/run_tests jwt -v -e`: 5/5 PASS.
- `bin/run_tests jwt --flatl -v -e`: 5/5 PASS.
- `bin/run_tests exs_jwt -v -e`: 2/2 PASS.
- `bin/run_tests exs_jwt --flatl -v -e`: 2/2 PASS.
- Direct PEM provider smoke: RS256 sign, public-key verify and private-key verify PASS; tampered signature rejected.
- `make -f Makefile.wasm -n fleditor-wasm`: dry-run confirms the Emscripten CMake build and static-library link are wired. `emcc`/`emcmake` are not installed here, so no WASM compile/runtime result is claimed.
- Added `test/fleditor/wasm_jwt_crypto_smoke.mjs` and `make fleditor-wasm-jwt-smoke`; this test is authored but not yet run.

## Security and compatibility requirements

- `alg` is caller policy; never infer allowed algorithms from the JWT header.
- RSA uses PKCS#1 v1.5 explicitly, never provider defaults or PSS.
- Reject non-RSA keys and RSA moduli below 2048 bits.
- Accept unencrypted PEM and DER private keys for signing; accept PEM/DER public keys for verification. A private key may also be used for verification through its public component.
- Do not accept certificates implicitly or encrypted private keys.
- HMAC secrets and RSA key material remain distinct; HMAC secrets are never parsed as RSA keys.
- Runtime entropy must come from a CSPRNG. If the platform entropy source fails, RSA operations fail closed.
- Do not use FlatL's non-cryptographic `hash.randomBytes()` for cryptographic entropy.
- Cross-platform completion requires Native-sign/WASM-verify and WASM-sign/Native-verify with the same fixed keypair and compact token.
- No RSA feature is considered cross-platform complete until an actual Emscripten link and runtime test pass.

## Remaining work

1. Run `make fleditor-wasm-jwt-smoke` in the Emscripten environment and fix any platform-specific compile/link/runtime issues.
2. Add explicit Native-sign/WASM-verify and WASM-sign/Native-verify token exchange coverage.
3. Review package size and linker dead-stripping for the final WASM output.
