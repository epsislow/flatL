#ifndef FLAT_JWT_CRYPTO_H
#define FLAT_JWT_CRYPTO_H

#include <stddef.h>

#define FLAT_JWT_SIGNATURE_MAX 512u

/*
 * Platform-neutral JWT signature backend.
 *
 * The JWT module owns serialization and algorithm policy. This layer owns
 * cryptographic signing and verification. It is intentionally independent
 * of TLS and is compiled for both native and WASM builds.
 *
 * Supported algorithms: HS256/384/512 and RS256/384/512.
 * RSA uses the vendored TF-PSA-Crypto public-key implementation.
 */
int flat_jwt_crypto_sign(const char *alg,
                         const unsigned char *key, size_t key_len,
                         const unsigned char *message, size_t message_len,
                         unsigned char *signature, size_t *signature_len,
                         char *why, size_t why_sz, int *provider_code);

int flat_jwt_crypto_verify(const char *alg,
                           const unsigned char *key, size_t key_len,
                           const unsigned char *message, size_t message_len,
                           const unsigned char *signature, size_t signature_len,
                           int *valid, char *why, size_t why_sz, int *provider_code);

#endif
