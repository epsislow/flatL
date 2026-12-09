# FlatL TF-PSA-Crypto build profile

This is a FlatL-focused source subset based on upstream TF-PSA-Crypto 1.3.0.
It retains the upstream CMake build and generation scripts, the core library,
platform, extras, utilities, public headers, and the builtin/everest/p256-m
source drivers. The PQCP/ML-DSA implementation and unrelated upstream tests,
programs, and documentation are omitted.

## Enabled cryptography

- RSA PKCS#1 v1.5 signatures (`PSA_ALG_RSA_PKCS1V15_SIGN`).
- HMAC (`PSA_ALG_HMAC`).
- SHA-256, SHA-384, SHA-512.
- CTR_DRBG for cryptographic randomness.
- RSA public-key import and RSA key-pair import.

## Entropy integration requirement

`MBEDTLS_PSA_DRIVER_GET_ENTROPY` is enabled. FlatL must provide the platform
callback declared by `mbedtls/platform.h`:

```c
int mbedtls_platform_get_entropy(
    psa_driver_get_entropy_flags_t flags,
    size_t *estimate_bits,
    unsigned char *output,
    size_t output_size);
```

The callback must obtain cryptographically secure entropy from the host
platform. Native and WASM implementations must use their respective secure
random sources; do not substitute `hash.randomBytes()` or a non-cryptographic
PRNG. This package has been compile-tested with the callback left unresolved
in the static archive. Runtime entropy behavior must be validated by FlatL's
Native and WASM integration tests.

## Build

```sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DTF_PSA_CRYPTO_CONFIG_FILE="$PWD/configs/flatl-jwt-config.h" \
  -DGEN_FILES=ON \
  -DENABLE_TESTING=OFF \
  -DENABLE_PROGRAMS=OFF \
  -DUSE_STATIC_TF_PSA_CRYPTO_LIBRARY=ON \
  -DUSE_SHARED_TF_PSA_CRYPTO_LIBRARY=OFF \
  -DINSTALL_TF_PSA_CRYPTO_HEADERS=OFF
cmake --build build --parallel
```

`GEN_FILES=ON` regenerates driver wrappers and configuration checks. The
package also supports `GEN_FILES=OFF` using the checked-in generated files.

## Local FlatL modifications

- `drivers/CMakeLists.txt`: PQCP/ML-DSA is excluded from the build.
- `dispatch/psa_crypto_driver_wrappers_no_static.h`: removed the unconditional
  ML-DSA private-header include because that driver is not part of this subset.
- `configs/flatl-jwt-config.h`: FlatL JWT algorithm profile.
