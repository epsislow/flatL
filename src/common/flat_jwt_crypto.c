#include "flat_jwt_crypto.h"

#include "flat_hash.h"

#include <string.h>

static void jwt_crypto_why(char *why, size_t why_sz, const char *value) {
    if (why && why_sz) {
        size_t n = strlen(value);
        if (n >= why_sz) n = why_sz - 1;
        memcpy(why, value, n);
        why[n] = '\0';
    }
}

static const char *jwt_crypto_hash_name(const char *alg) {
    if (!alg) return NULL;
    if (strcmp(alg, "HS256") == 0) return "sha256";
    if (strcmp(alg, "HS384") == 0) return "sha384";
    if (strcmp(alg, "HS512") == 0) return "sha512";
    return NULL;
}

int flat_jwt_crypto_sign(const char *alg,
                         const unsigned char *key, size_t key_len,
                         const unsigned char *message, size_t message_len,
                         unsigned char *signature, size_t *signature_len,
                         char *why, size_t why_sz) {
    const char *hash_name = jwt_crypto_hash_name(alg);
    if (why && why_sz) why[0] = '\0';
    if (!hash_name) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.unsupported");
        return -1;
    }
    return flat_hash_hmac(hash_name, key, key_len, message, message_len,
                          signature, signature_len, why, why_sz);
}

int flat_jwt_crypto_verify(const char *alg,
                           const unsigned char *key, size_t key_len,
                           const unsigned char *message, size_t message_len,
                           const unsigned char *signature, size_t signature_len,
                           int *valid, char *why, size_t why_sz) {
    unsigned char expected[FLAT_HASH_DIGEST_MAX];
    size_t expected_len = 0, i;
    unsigned char diff = 0;
    int rc = -1;
    if (valid) *valid = 0;
    memset(expected, 0, sizeof expected);
    if (why && why_sz) why[0] = '\0';
    if (!valid || (!signature && signature_len)) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.args");
        goto done;
    }
    if (flat_jwt_crypto_sign(alg, key, key_len, message, message_len,
                             expected, &expected_len, why, why_sz) != 0) goto done;
    if (signature_len != expected_len) {
        rc = 0;
        goto done;
    }
    for (i = 0; i < expected_len; i++) diff |= (unsigned char)(expected[i] ^ signature[i]);
    *valid = (diff == 0);
    rc = 0;
done:
    {
        volatile unsigned char *p = expected;
        for (i = 0; i < sizeof expected; i++) p[i] = 0;
    }
    return rc;
}
