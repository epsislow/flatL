#include "flat_jwt_crypto.h"

#include "flat_hash.h"

#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <psa/crypto.h>

#include <string.h>
#include <stdlib.h>

static void jwt_crypto_why(char *why, size_t why_sz, const char *value) {
    if (why && why_sz) {
        size_t n = strlen(value);
        if (n >= why_sz) n = why_sz - 1;
        memcpy(why, value, n);
        why[n] = '\0';
    }
}

static const char *jwt_hmac_hash_name(const char *alg) {
    if (!alg) return NULL;
    if (strcmp(alg, "HS256") == 0) return "sha256";
    if (strcmp(alg, "HS384") == 0) return "sha384";
    if (strcmp(alg, "HS512") == 0) return "sha512";
    return NULL;
}

static const char *jwt_rsa_hash_name(const char *alg) {
    if (!alg) return NULL;
    if (strcmp(alg, "RS256") == 0) return "sha256";
    if (strcmp(alg, "RS384") == 0) return "sha384";
    if (strcmp(alg, "RS512") == 0) return "sha512";
    return NULL;
}

static mbedtls_md_type_t jwt_rsa_md_type(const char *alg) {
    if (strcmp(alg, "RS256") == 0) return MBEDTLS_MD_SHA256;
    if (strcmp(alg, "RS384") == 0) return MBEDTLS_MD_SHA384;
    if (strcmp(alg, "RS512") == 0) return MBEDTLS_MD_SHA512;
    return MBEDTLS_MD_NONE;
}

static int jwt_is_rsa_alg(const char *alg) {
    return jwt_rsa_hash_name(alg) != NULL;
}

static int jwt_crypto_init(char *why, size_t why_sz, int *provider_code) {
    psa_status_t status = psa_crypto_init();
    if (status != PSA_SUCCESS) {
        if (provider_code) *provider_code = (int)status;
        jwt_crypto_why(why, why_sz, "jwt.crypto.init");
        return -1;
    }
    return 0;
}

/*
 * Parse only an RSA key. PEM input is copied and NUL-terminated because the
 * upstream parser requires the terminating byte to be included in keylen.
 * DER input is passed at its exact length so trailing bytes are rejected.
 */
static int jwt_rsa_parse_key(mbedtls_pk_context *pk,
                             const unsigned char *key, size_t key_len,
                             int require_private,
                             char *why, size_t why_sz) {
    unsigned char *pem = NULL;
    const unsigned char *input = key;
    size_t input_len = key_len;
    int is_pem, ret;
    psa_key_type_t type;

    if (!key || key_len == 0 || key_len > 65536u) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.key");
        return -1;
    }
    is_pem = key_len >= 10 && memcmp(key, "-----BEGIN", 10) == 0;
    if (is_pem) {
        pem = (unsigned char *) malloc(key_len + 1);
        if (!pem) {
            jwt_crypto_why(why, why_sz, "jwt.crypto.memory");
            return -1;
        }
        memcpy(pem, key, key_len);
        pem[key_len] = 0;
        input = pem;
        input_len = key_len + 1;
    }

    mbedtls_pk_init(pk);
    if (require_private) {
        ret = mbedtls_pk_parse_key(pk, input, input_len, NULL, 0);
    } else {
        ret = mbedtls_pk_parse_public_key(pk, input, input_len);
        if (ret != 0) {
            mbedtls_pk_free(pk);
            mbedtls_pk_init(pk);
            ret = mbedtls_pk_parse_key(pk, input, input_len, NULL, 0);
        }
    }
    if (pem) {
        volatile unsigned char *wipe = pem;
        size_t i;
        for (i = 0; i <= key_len; i++) wipe[i] = 0;
        free(pem);
    }
    if (ret != 0) {
        mbedtls_pk_free(pk);
        jwt_crypto_why(why, why_sz, "jwt.crypto.key_format");
        return -1;
    }

    type = mbedtls_pk_get_key_type(pk);
    if (type != PSA_KEY_TYPE_RSA_KEY_PAIR && type != PSA_KEY_TYPE_RSA_PUBLIC_KEY) {
        mbedtls_pk_free(pk);
        jwt_crypto_why(why, why_sz, "jwt.crypto.key_type");
        return -1;
    }
    if (require_private && type != PSA_KEY_TYPE_RSA_KEY_PAIR) {
        mbedtls_pk_free(pk);
        jwt_crypto_why(why, why_sz, "jwt.crypto.private_key_required");
        return -1;
    }
    if (mbedtls_pk_get_bitlen(pk) < 2048u) {
        mbedtls_pk_free(pk);
        jwt_crypto_why(why, why_sz, "jwt.crypto.rsa_min_bits");
        return -1;
    }
    return 0;
}

static int jwt_rsa_sign(const char *alg,
                        const unsigned char *key, size_t key_len,
                        const unsigned char *message, size_t message_len,
                        unsigned char *signature, size_t *signature_len,
                        char *why, size_t why_sz, int *provider_code) {
    mbedtls_pk_context pk;
    unsigned char digest[64];
    size_t digest_len = 0;
    int ret = -1;
    const char *hash_name = jwt_rsa_hash_name(alg);
    mbedtls_md_type_t md_type = jwt_rsa_md_type(alg);

    memset(digest, 0, sizeof digest);
    if (!signature || !signature_len || (!message && message_len) || !hash_name || md_type == MBEDTLS_MD_NONE) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.args");
        goto done;
    }
    *signature_len = 0;
    if (jwt_crypto_init(why, why_sz, provider_code) != 0) goto done;
    if (jwt_rsa_parse_key(&pk, key, key_len, 1, why, why_sz) != 0) goto done;
    if (flat_hash_digest(hash_name, message, message_len, digest, &digest_len, why, why_sz) != 0) {
        mbedtls_pk_free(&pk);
        goto done;
    }
    ret = mbedtls_pk_sign_ext(MBEDTLS_PK_SIGALG_RSA_PKCS1V15, &pk, md_type,
                              digest, digest_len, signature,
                              FLAT_JWT_SIGNATURE_MAX, signature_len);
    mbedtls_pk_free(&pk);
    if (ret != 0 || *signature_len == 0 || *signature_len > FLAT_JWT_SIGNATURE_MAX) {
        if (provider_code && ret != 0) *provider_code = ret;
        *signature_len = 0;
        jwt_crypto_why(why, why_sz, "jwt.crypto.rsa_sign");
        ret = -1;
    } else {
        ret = 0;
    }
done:
    {
        volatile unsigned char *p = digest;
        size_t i;
        for (i = 0; i < sizeof digest; i++) p[i] = 0;
    }
    return ret;
}

static int jwt_rsa_verify(const char *alg,
                          const unsigned char *key, size_t key_len,
                          const unsigned char *message, size_t message_len,
                          const unsigned char *signature, size_t signature_len,
                          int *valid, char *why, size_t why_sz, int *provider_code) {
    mbedtls_pk_context pk;
    unsigned char digest[64];
    size_t digest_len = 0;
    int ret = -1;
    const char *hash_name = jwt_rsa_hash_name(alg);
    mbedtls_md_type_t md_type = jwt_rsa_md_type(alg);

    memset(digest, 0, sizeof digest);
    if (valid) *valid = 0;
    if (!valid || !signature || signature_len == 0 || signature_len > FLAT_JWT_SIGNATURE_MAX ||
        (!message && message_len) || !hash_name || md_type == MBEDTLS_MD_NONE) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.args");
        goto done;
    }
    if (jwt_crypto_init(why, why_sz, provider_code) != 0) goto done;
    if (jwt_rsa_parse_key(&pk, key, key_len, 0, why, why_sz) != 0) goto done;
    if (flat_hash_digest(hash_name, message, message_len, digest, &digest_len, why, why_sz) != 0) {
        mbedtls_pk_free(&pk);
        goto done;
    }
    ret = mbedtls_pk_verify_ext(MBEDTLS_PK_SIGALG_RSA_PKCS1V15, &pk, md_type,
                                digest, digest_len, signature, signature_len);
    mbedtls_pk_free(&pk);
    if (ret == 0) {
        *valid = 1;
        ret = 0;
    } else if (ret == PSA_ERROR_INVALID_SIGNATURE) {
        *valid = 0;
        ret = 0;
    } else {
        if (provider_code) *provider_code = ret;
        jwt_crypto_why(why, why_sz, "jwt.crypto.rsa_verify");
        ret = -1;
    }
done:
    {
        volatile unsigned char *p = digest;
        size_t i;
        for (i = 0; i < sizeof digest; i++) p[i] = 0;
    }
    return ret;
}

int flat_jwt_crypto_sign(const char *alg,
                         const unsigned char *key, size_t key_len,
                         const unsigned char *message, size_t message_len,
                         unsigned char *signature, size_t *signature_len,
                         char *why, size_t why_sz, int *provider_code) {
    const char *hash_name = jwt_hmac_hash_name(alg);
    if (why && why_sz) why[0] = '\0';
    if (provider_code) *provider_code = 0;
    if (jwt_is_rsa_alg(alg)) {
        return jwt_rsa_sign(alg, key, key_len, message, message_len,
                            signature, signature_len, why, why_sz, provider_code);
    }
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
                           int *valid, char *why, size_t why_sz, int *provider_code) {
    unsigned char expected[FLAT_JWT_SIGNATURE_MAX];
    size_t expected_len = 0, i;
    unsigned char diff = 0;
    int rc = -1;
    if (valid) *valid = 0;
    memset(expected, 0, sizeof expected);
    if (why && why_sz) why[0] = '\0';
    if (provider_code) *provider_code = 0;
    if (!valid || (!signature && signature_len)) {
        jwt_crypto_why(why, why_sz, "jwt.crypto.args");
        goto done;
    }
    if (jwt_is_rsa_alg(alg)) {
        rc = jwt_rsa_verify(alg, key, key_len, message, message_len,
                            signature, signature_len, valid, why, why_sz, provider_code);
        goto done;
    }
    if (flat_jwt_crypto_sign(alg, key, key_len, message, message_len,
                             expected, &expected_len, why, why_sz, provider_code) != 0) goto done;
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
