#ifndef FLAT_JWT_CRYPTO_H
#define FLAT_JWT_CRYPTO_H

#include <stddef.h>

/*
 * Platform-neutral JWT signature backend.
 *
 * The JWT module owns serialization and algorithm policy. This layer owns
 * cryptographic signing and verification. It is intentionally independent
 * of TLS and is compiled for both native and WASM builds.
 *
 * Currently implemented: HS256, HS384, HS512.
 * RSA algorithms are deliberately unavailable until the portable RSA
 * provider is vendored and enabled for both targets.
 */
int flat_jwt_crypto_sign(const char *alg,
                         const unsigned char *key, size_t key_len,
                         const unsigned char *message, size_t message_len,
                         unsigned char *signature, size_t *signature_len,
                         char *why, size_t why_sz);

int flat_jwt_crypto_verify(const char *alg,
                           const unsigned char *key, size_t key_len,
                           const unsigned char *message, size_t message_len,
                           const unsigned char *signature, size_t signature_len,
                           int *valid, char *why, size_t why_sz);

#endif
