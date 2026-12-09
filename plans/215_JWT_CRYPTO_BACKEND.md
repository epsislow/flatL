# 215 — JWT Crypto Provider Boundary and RSA Backend Preparation

## Goal

Keep JWT serialization, claims validation and algorithm policy independent from
cryptographic implementations. The public `jwt.sign()` / `jwt.verify()` API
must remain identical on Native and WASM.

## Stage 783 implementation

- Add `include/flat_jwt_crypto.h` as the internal signature-provider contract.
- Add `src/common/flat_jwt_crypto.c`, compiled by both the native Makefile and
  `Makefile.wasm` only when `jwt=1`.
- Move HS256/HS384/HS512 signing and verification behind this boundary.
- Reuse `flat_hash_hmac()`; do not duplicate SHA or HMAC code.
- Keep constant-time MAC comparison inside the provider layer.
- Keep RSA algorithms unavailable until a portable RSA implementation is
  vendored and linked on both targets. No silent native-only RSA fallback.
- Add a regression case proving `RS256` is rejected while no RSA provider is
  enabled.

## RSA provider decision for the next stage

Use the Mbed TLS 4.1.x public-key layer as the portable provider, not
OpenSSL. Its PK API supports PEM/DER private and public key parsing and
explicit PKCS#1 v1.5 signature selection. JWT RS256, RS384 and RS512 map to
RSA PKCS#1 v1.5 signatures over SHA-256, SHA-384 and SHA-512 respectively.

Pinned upstream release: **Mbed TLS 4.1.2**. The official release page
publishes SHA-256
`392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126` for
`mbedtls-4.1.2.tar.bz2`. Do not use the GitHub-generated `source.tar.gz` or
`source.zip` snapshots: the upstream project notes that they omit submodules
and generated files.

The repository provides `scripts/fetch_mbedtls.sh` and `make fetch-mbedtls`
to download the official release archive, verify the pinned checksum, validate
the expected source layout, and extract it under
`external/mbedtls/mbedtls-4.1.2`. An existing source tree is accepted as
already installed only when its `FLATL_UPSTREAM_SOURCE.txt` marker contains
the pinned checksum. The fetch script requires `curl` or `wget`, `tar`, and
`sha256sum` or `shasum`. `MBEDTLS_ARCHIVE=/path/to/mbedtls-4.1.2.tar.bz2` may be
used to verify and install a locally obtained official archive.

Do not enable the TLS stack or link OpenSSL as part of this dependency. Only
the minimal required crypto, ASN.1, PEM and public-key sources/configuration
should be compiled. Build configuration must be shared between Native and
WASM, with platform entropy/RNG hooks kept out of deterministic
RSASSA-PKCS1-v1_5 signature generation unless required by the provider for
private-key blinding.

Relevant upstream API references:

- https://mbed-tls.readthedocs.io/projects/api/en/v4.1.1/api/file/pk_8h/
- https://mbed-tls.readthedocs.io/projects/api/en/v4.1.1/api/file/crypto__config_8h/
- https://github.com/Mbed-TLS/mbedtls/releases

## Security and compatibility requirements

- `alg` is still caller policy; never infer the allowed algorithm from the
  untrusted JWT header.
- RS algorithms must use PKCS#1 v1.5 explicitly, never provider defaults.
- Reject non-RSA keys for RS algorithms and enforce a minimum RSA modulus
  size of 2048 bits.
- Accept PEM and DER key encodings only after strict parser validation; do not
  accept certificates as keys implicitly.
- Reject private keys during verification only if the chosen parser contract
  requires public-key extraction; otherwise a private key may be used for
  verification as its public component.
- Keep HMAC and RSA key handling distinct. Never allow an HMAC secret to be
  interpreted as an RSA key or vice versa.
- Cross-platform tests must include Native-sign/WASM-verify and
  WASM-sign/Native-verify using the same fixed keypair and compact token.
- No RSA feature is considered complete until an actual Emscripten link and
  runtime test pass.

## Stage 784 — pinned dependency bootstrap

- Pin the current maintained Mbed TLS 4.1.2 official release and checksum.
- Add a reproducible fetch/verify/extract script and `make fetch-mbedtls`.
- Do not claim RSA support or change the JWT algorithm allowlist in this stage.
- The implementation environment has no outbound network access, so the
  official archive cannot be downloaded or checksum-verified locally here.
  The script is designed to perform that verification on the developer
  machine, including Termux/WSL, or against a locally supplied archive.
- RSA source integration and native/WASM compilation remain blocked until
  the verified source tree is available.

## Validation in stage 783

- Native build with `jwt=1 tls=0`.
- `jwt` suite with FLVM driver.
- `jwt` suite with FlatL driver.
- `exs_jwt` suite with both drivers.
- Confirm `Makefile.wasm` includes the shared provider source and no OpenSSL
  link flags are introduced. Actual Emscripten build remains a separate
  validation because `emcc` is not present in the implementation environment.

## Remaining work

Stage 785 consumes the verified Mbed TLS 4.1.2 source tree, adds the minimal
build configuration and selected crypto sources, implements RSA key
parsing/sign/verify in the provider, and adds cross-platform RS256/384/512
tests. Public JWT API and the existing HS algorithms remain unchanged.
