#include "flat_date.h"
#include "flat_enc.h"
#include "flat_hash.h"
#include "flat_jwt_crypto.h"
#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_value.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JWT_JSON_MAX 16384u
#define JWT_TOKEN_MAX 32768u
#define JWT_SEGMENT_MAX 22000u

typedef struct {
    char *part[3];
    int count;
} JwtArgs;

static void jwt_capture_provider_error(FlatNativeCtx *ctx, const char *why, int provider_code) {
    char message[256];
    if (!ctx || !ctx->external_error || provider_code == 0) return;
    snprintf(message, sizeof message, "TF-PSA-Crypto RSA backend failure (%s)",
             why && why[0] ? why : "unknown operation");
    (void)flat_external_error_set(ctx->external_error, "tf-psa-crypto",
                                  message, 1, provider_code, 0, 0);
}

static int jwt_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}

static void jwt_release_args(FlatNativeCtx *ctx, FlatValue *v, int n) {
    int i;
    for (i = 0; i < n; i++) flat_native_parse_rhs_release(ctx, &v[i]);
}

static int jwt_split_args(char *s, JwtArgs *out) {
    int depth = 0;
    char q = 0;
    char *p, *start;
    if (!s || !out) return -1;
    memset(out, 0, sizeof *out);
    start = s;
    for (p = s; ; p++) {
        char c = *p;
        if (q) {
            if (c == q && (p == s || p[-1] != '\\')) q = 0;
        } else if (c == '\'' || c == '"') {
            q = c;
        } else if (c == '[' || c == '{' || c == '(') {
            depth++;
        } else if ((c == ']' || c == '}' || c == ')') && depth > 0) {
            depth--;
        } else if ((c == ',' && depth == 0) || c == '\0') {
            if (out->count >= 3) return -1;
            if (c) *p = '\0';
            out->part[out->count++] = flat_native_trim(start);
            if (!c) break;
            start = p + 1;
        }
        if (!c) break;
    }
    return 0;
}

static int jwt_parse_values(FlatNativeCtx *ctx, const JwtArgs *args, FlatValue *values) {
    int i;
    memset(values, 0, sizeof(FlatValue) * (size_t)args->count);
    for (i = 0; i < args->count; i++) {
        if (flat_native_parse_rhs(ctx, args->part[i], &values[i]) != 0) {
            jwt_release_args(ctx, values, args->count);
            return -1;
        }
    }
    return 0;
}

static int jwt_value_bytes(FlatNativeCtx *ctx, const FlatValue *v,
                           unsigned char **out, size_t *len) {
    const uint8_t *p = NULL;
    size_t n = 0;
    unsigned char *copy;
    if (!ctx || !v || !out || !len) return -1;
    if (v->tag == VAL_STR_INLINE) {
        p = (const uint8_t *)v->u.ins.bytes;
        n = v->u.ins.len;
    } else if (v->tag == VAL_STR_REF) {
        p = flat_pool_read(ctx->pool, v->u.ref_id, &n);
        if (!p) return -1;
    } else return -1;
    copy = (unsigned char *)malloc(n ? n : 1);
    if (!copy) return -1;
    if (n) memcpy(copy, p, n);
    *out = copy;
    *len = n;
    return 0;
}

static int jwt_value_cstr(FlatNativeCtx *ctx, const FlatValue *v, char **out) {
    unsigned char *bytes = NULL;
    size_t n = 0;
    char *s;
    if (jwt_value_bytes(ctx, v, &bytes, &n) != 0) return -1;
    if (n == 0 || memchr(bytes, 0, n) != NULL) { free(bytes); return -1; }
    s = (char *)realloc(bytes, n + 1);
    if (!s) { free(bytes); return -1; }
    s[n] = '\0';
    *out = s;
    return 0;
}

static int jwt_out_string(FlatNativeCtx *ctx, const char *s, size_t n) {
    uint32_t ref;
    if (!ctx || !ctx->out) return -1;
    if (n <= FLAT_INLINE_STR_MAX) {
        if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_str_inline(ctx->out, s, n);
    }
    if (flat_pool_alloc_copy(ctx->pool, s, n, &ref) != 0) return jwt_fail(ctx, "jwt.memory");
    if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_str_ref(ctx->out, ref);
}

static const char *jwt_hash_name(const char *alg) {
    if (!alg) return NULL;
    if (strcmp(alg, "HS256") == 0) return "sha256";
    if (strcmp(alg, "HS384") == 0) return "sha384";
    if (strcmp(alg, "HS512") == 0) return "sha512";
    return NULL;
}

static size_t jwt_min_key_len(const char *alg) {
    if (strcmp(alg, "HS256") == 0) return 32;
    if (strcmp(alg, "HS384") == 0) return 48;
    if (strcmp(alg, "HS512") == 0) return 64;
    return 0;
}

static int jwt_alg_supported(const char *alg) {
    return jwt_hash_name(alg) != NULL ||
           (alg && (strcmp(alg, "RS256") == 0 ||
                    strcmp(alg, "RS384") == 0 ||
                    strcmp(alg, "RS512") == 0));
}

static int jwt_get_alg(FlatNativeCtx *ctx, const FlatValue *options, char **alg_out) {
    FlatValue v;
    if (!options || options->tag != VAL_OBJECT ||
        flat_obj_get(ctx->coll, options->u.coll_id, "alg", &v) != 0 ||
        jwt_value_cstr(ctx, &v, alg_out) != 0) return -1;
    if (!jwt_alg_supported(*alg_out)) { free(*alg_out); *alg_out = NULL; return -1; }
    return 0;
}

static int jwt_segment_valid(const char *s, size_t n) {
    size_t i;
    if (!s || n == 0 || n > JWT_SEGMENT_MAX || (n % 4u) == 1u) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
    }
    return 1;
}

static int jwt_decode_json_segment(const char *s, size_t n, FlatNativeCtx *ctx, FlatValue *out) {
    unsigned char *raw = NULL;
    size_t raw_len = 0, canonical_len = 0;
    char *canonical = NULL;
    char why[64];
    int rc = -1;
    if (!jwt_segment_valid(s, n) || flat_enc_decode("base64url", s, n, &raw, &raw_len, why, sizeof why) != 0)
        return -1;
    canonical = flat_enc_base64url_encode(raw, raw_len, &canonical_len);
    if (!canonical || canonical_len != n || memcmp(canonical, s, n) != 0) goto done;
    if (raw_len == 0 || raw_len > JWT_JSON_MAX || memchr(raw, 0, raw_len) != NULL) goto done;
    {
        char *json = (char *)malloc(raw_len + 1);
        if (!json) goto done;
        memcpy(json, raw, raw_len);
        json[raw_len] = '\0';
        rc = flat_json_parse_object(json, out, ctx->pool, ctx->coll);
        free(json);
    }
done:
    free(canonical);
    free(raw);
    return rc;
}

typedef struct {
    FlatValue header;
    FlatValue claims;
    const char *signing_input;
    size_t signing_input_len;
    const char *signature;
    size_t signature_len;
} JwtDecoded;

static int jwt_decode_parts(FlatNativeCtx *ctx, const char *token, size_t token_len, JwtDecoded *out) {
    const char *dot1, *dot2;
    size_t hlen, plen;
    memset(out, 0, sizeof *out);
    if (!token || token_len == 0 || token_len > JWT_TOKEN_MAX) return -1;
    dot1 = (const char *)memchr(token, '.', token_len);
    if (!dot1) return -1;
    dot2 = (const char *)memchr(dot1 + 1, '.', token_len - (size_t)(dot1 + 1 - token));
    if (!dot2 || memchr(dot2 + 1, '.', token_len - (size_t)(dot2 + 1 - token))) return -1;
    hlen = (size_t)(dot1 - token);
    plen = (size_t)(dot2 - dot1 - 1);
    out->signature = dot2 + 1;
    out->signature_len = token_len - (size_t)(out->signature - token);
    if (!jwt_segment_valid(token, hlen) || !jwt_segment_valid(dot1 + 1, plen) ||
        !jwt_segment_valid(out->signature, out->signature_len)) return -1;
    if (jwt_decode_json_segment(token, hlen, ctx, &out->header) != 0) return -1;
    /* Keep the first parsed object alive while the collection parser builds the second. */
    flat_value_retain(ctx->coll, ctx->pool, &out->header);
    if (jwt_decode_json_segment(dot1 + 1, plen, ctx, &out->claims) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &out->header);
        return -1;
    }
    flat_value_retain(ctx->coll, ctx->pool, &out->claims);
    out->signing_input = token;
    out->signing_input_len = (size_t)(dot2 - token);
    return 0;
}


static int jwt_get_option(FlatNativeCtx *ctx, const FlatValue *options,
                          const char *name, FlatValue *out) {
    if (!options || options->tag != VAL_OBJECT) return -1;
    return flat_obj_get(ctx->coll, options->u.coll_id, name, out);
}

static int jwt_get_optional_string(FlatNativeCtx *ctx, const FlatValue *options,
                                   const char *name, char **out) {
    FlatValue v;
    *out = NULL;
    if (jwt_get_option(ctx, options, name, &v) != 0) return 0;
    return jwt_value_cstr(ctx, &v, out) == 0 ? 1 : -1;
}

static int jwt_get_numeric_claim(FlatNativeCtx *ctx, const FlatValue *claims,
                                 const char *name, double *out) {
    FlatValue v;
    if (flat_obj_get(ctx->coll, claims->u.coll_id, name, &v) != 0) return 0;
    if (v.tag != VAL_NUMBER) return -1;
    *out = flat_number_as_f64(&v);
    if (*out != *out || *out > 9.0e15 || *out < -9.0e15) return -1;
    return 1;
}

static int jwt_string_equals(FlatNativeCtx *ctx, const FlatValue *v, const char *expected) {
    char *actual = NULL;
    int equal;
    if (!expected || jwt_value_cstr(ctx, v, &actual) != 0) return 0;
    equal = strcmp(actual, expected) == 0;
    free(actual);
    return equal;
}

static int jwt_audience_matches(FlatNativeCtx *ctx, const FlatValue *claim,
                                const char *expected) {
    int i, count, matched = 0;
    if (claim->tag == VAL_STR_INLINE || claim->tag == VAL_STR_REF) {
        char *value = NULL;
        int valid;
        if (jwt_value_cstr(ctx, claim, &value) != 0) return 0;
        valid = value[0] != '\0' && strcmp(value, expected) == 0;
        free(value);
        return valid;
    }
    if (claim->tag != VAL_LIST || flat_list_len(ctx->coll, claim->u.coll_id, &count) != 0 || count == 0)
        return 0;
    for (i = 0; i < count; i++) {
        FlatValue item;
        char *value = NULL;
        if (flat_list_get(ctx->coll, claim->u.coll_id, i, &item) != 0 ||
            (item.tag != VAL_STR_INLINE && item.tag != VAL_STR_REF) ||
            jwt_value_cstr(ctx, &item, &value) != 0) {
            free(value);
            return 0;
        }
        if (value[0] == '\0') {
            free(value);
            return 0;
        }
        if (strcmp(value, expected) == 0) matched = 1;
        free(value);
    }
    return matched;
}

static int jwt_audience_type_valid(FlatNativeCtx *ctx, const FlatValue *claim) {
    int i, count;
    if (claim->tag == VAL_STR_INLINE || claim->tag == VAL_STR_REF) {
        char *value = NULL;
        int valid;
        if (jwt_value_cstr(ctx, claim, &value) != 0) return 0;
        valid = value[0] != '\0';
        free(value);
        return valid;
    }
    if (claim->tag != VAL_LIST || flat_list_len(ctx->coll, claim->u.coll_id, &count) != 0 || count == 0)
        return 0;
    for (i = 0; i < count; i++) {
        FlatValue item;
        char *value = NULL;
        if (flat_list_get(ctx->coll, claim->u.coll_id, i, &item) != 0 ||
            (item.tag != VAL_STR_INLINE && item.tag != VAL_STR_REF) ||
            jwt_value_cstr(ctx, &item, &value) != 0) {
            free(value);
            return 0;
        }
        if (value[0] == '\0') {
            free(value);
            return 0;
        }
        free(value);
    }
    return 1;
}

static int jwt_validate_required(FlatNativeCtx *ctx, const FlatValue *claims,
                                 const FlatValue *options) {
    FlatValue required;
    int i, count;
    if (jwt_get_option(ctx, options, "require", &required) != 0) return 1;
    if (required.tag != VAL_LIST || flat_list_len(ctx->coll, required.u.coll_id, &count) != 0)
        return 0;
    for (i = 0; i < count; i++) {
        FlatValue item, present;
        char *name = NULL;
        if (flat_list_get(ctx->coll, required.u.coll_id, i, &item) != 0 ||
            jwt_value_cstr(ctx, &item, &name) != 0) return 0;
        if (name[0] == '\0' || strlen(name) > FLAT_OBJ_KEY_MAX ||
            flat_obj_get(ctx->coll, claims->u.coll_id, name, &present) != 0) {
            free(name);
            return 0;
        }
        free(name);
    }
    return 1;
}

/* Validate registered NumericDate claims and optional issuer/audience/subject policy.
 * Return 1 when valid, 0 when invalid. */
static int jwt_validate_claims(FlatNativeCtx *ctx, const FlatValue *claims,
                               const FlatValue *options) {
    double now = (double)flat_date_now_sec(ctx->date), leeway = 0.0, value;
    FlatValue v;
    char *issuer = NULL, *audience = NULL, *subject = NULL;
    int rc = 0, present;

    if (jwt_get_option(ctx, options, "leeway", &v) == 0) {
        if (v.tag != VAL_NUMBER) goto done;
        leeway = flat_number_as_f64(&v);
        if (leeway < 0.0 || leeway > 86400.0 || leeway != leeway) goto done;
    }

    present = jwt_get_numeric_claim(ctx, claims, "exp", &value);
    if (present < 0 || (present == 1 && now >= value + leeway)) goto done;
    present = jwt_get_numeric_claim(ctx, claims, "nbf", &value);
    if (present < 0 || (present == 1 && now + leeway < value)) goto done;
    present = jwt_get_numeric_claim(ctx, claims, "iat", &value);
    if (present < 0 || (present == 1 && value > now + leeway)) goto done;

    present = jwt_get_optional_string(ctx, options, "issuer", &issuer);
    if (present < 0) goto done;
    if (present == 1) {
        if (flat_obj_get(ctx->coll, claims->u.coll_id, "iss", &v) != 0 ||
            !jwt_string_equals(ctx, &v, issuer)) goto done;
    } else if (flat_obj_get(ctx->coll, claims->u.coll_id, "iss", &v) == 0 &&
               v.tag != VAL_STR_INLINE && v.tag != VAL_STR_REF) goto done;

    present = jwt_get_optional_string(ctx, options, "audience", &audience);
    if (present < 0) goto done;
    if (present == 1) {
        if (flat_obj_get(ctx->coll, claims->u.coll_id, "aud", &v) != 0 ||
            !jwt_audience_matches(ctx, &v, audience)) goto done;
    } else if (flat_obj_get(ctx->coll, claims->u.coll_id, "aud", &v) == 0 &&
               !jwt_audience_type_valid(ctx, &v)) goto done;

    present = jwt_get_optional_string(ctx, options, "subject", &subject);
    if (present < 0) goto done;
    if (present == 1) {
        if (flat_obj_get(ctx->coll, claims->u.coll_id, "sub", &v) != 0 ||
            !jwt_string_equals(ctx, &v, subject)) goto done;
    } else if (flat_obj_get(ctx->coll, claims->u.coll_id, "sub", &v) == 0 &&
               v.tag != VAL_STR_INLINE && v.tag != VAL_STR_REF) goto done;

    if (!jwt_validate_required(ctx, claims, options)) goto done;
    rc = 1;
done:
    free(issuer);
    free(audience);
    free(subject);
    return rc;
}

static int jwt_header_alg(FlatNativeCtx *ctx, const FlatValue *header, char **alg_out) {
    FlatValue v;
    if (!header || header->tag != VAL_OBJECT ||
        flat_obj_get(ctx->coll, header->u.coll_id, "alg", &v) != 0 ||
        jwt_value_cstr(ctx, &v, alg_out) != 0) return -1;
    return 0;
}

static int jwt_make_decode_result(FlatNativeCtx *ctx, const FlatValue *header,
                                  const FlatValue *claims) {
    static const char keys[2][FLAT_OBJ_KEY_MAX + 1] = {"header", "claims"};
    FlatValue vals[2];
    uint32_t id;
    vals[0] = *header;
    vals[1] = *claims;
    if (flat_obj_build(ctx->coll, ctx->pool, keys, vals, 2, &id) != 0) return jwt_fail(ctx, "jwt.memory");
    if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, id);
}

int flat_native_jwt_sign(FlatNativeCtx *ctx) {
    char buf[4096], header_json[128], payload_json[JWT_JSON_MAX + 1];
    JwtArgs args;
    FlatValue vals[3];
    unsigned char *key = NULL, mac[FLAT_JWT_SIGNATURE_MAX];
    size_t key_len = 0, payload_len, h64_len = 0, p64_len = 0, mac_len = 0, s64_len = 0;
    char *alg = NULL, *h64 = NULL, *p64 = NULL, *s64 = NULL, *token = NULL;
    char why[64];
    int provider_code = 0;
    int rc = -1;
    memset(vals, 0, sizeof vals);
    if (!ctx || !ctx->inner || !ctx->out) return -1;
    ctx->panic_detail[0] = '\0';
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (jwt_split_args(buf, &args) != 0 || args.count != 3 || jwt_parse_values(ctx, &args, vals) != 0)
        return jwt_fail(ctx, "jwt.sign.args");
    if (vals[0].tag != VAL_OBJECT) { jwt_fail(ctx, "jwt.sign.claims"); goto done; }
    if (jwt_value_bytes(ctx, &vals[1], &key, &key_len) != 0) { jwt_fail(ctx, "jwt.sign.key"); goto done; }
    if (jwt_get_alg(ctx, &vals[2], &alg) != 0) { jwt_fail(ctx, "jwt.sign.algorithm"); goto done; }
    if (jwt_min_key_len(alg) && key_len < jwt_min_key_len(alg)) { jwt_fail(ctx, "jwt.sign.key_size"); goto done; }
    if (flat_json_stringify(&vals[0], ctx->pool, ctx->coll, payload_json, sizeof payload_json) != 0) {
        jwt_fail(ctx, "jwt.sign.claims"); goto done;
    }
    payload_len = strlen(payload_json);
    snprintf(header_json, sizeof header_json, "{\"alg\":\"%s\",\"typ\":\"JWT\"}", alg);
    h64 = flat_enc_base64url_encode((const unsigned char *)header_json, strlen(header_json), &h64_len);
    p64 = flat_enc_base64url_encode((const unsigned char *)payload_json, payload_len, &p64_len);
    if (!h64 || !p64) { jwt_fail(ctx, "jwt.memory"); goto done; }
    token = (char *)malloc(h64_len + p64_len + 2 + 128);
    if (!token) { jwt_fail(ctx, "jwt.memory"); goto done; }
    memcpy(token, h64, h64_len); token[h64_len] = '.';
    memcpy(token + h64_len + 1, p64, p64_len);
    token[h64_len + 1 + p64_len] = '\0';
    why[0] = '\0';
    if (flat_jwt_crypto_sign(alg, key, key_len, (const unsigned char *)token,
                             h64_len + 1 + p64_len, mac, &mac_len, why, sizeof why, &provider_code) != 0) {
        jwt_capture_provider_error(ctx, why, provider_code);
        jwt_fail(ctx, why[0] ? why : "jwt.sign.crypto"); goto done;
    }
    s64 = flat_enc_base64url_encode(mac, mac_len, &s64_len);
    if (!s64) { jwt_fail(ctx, "jwt.memory"); goto done; }
    {
        char *grown = (char *)realloc(token, h64_len + p64_len + s64_len + 3);
        if (!grown) { jwt_fail(ctx, "jwt.memory"); goto done; }
        token = grown;
    }
    token[h64_len + 1 + p64_len] = '.';
    memcpy(token + h64_len + p64_len + 2, s64, s64_len);
    token[h64_len + p64_len + s64_len + 2] = '\0';
    rc = jwt_out_string(ctx, token, h64_len + p64_len + s64_len + 2);
done:
    if (key) { volatile unsigned char *p = key; size_t i; for (i = 0; i < key_len; i++) p[i] = 0; }
    { volatile unsigned char *p = mac; size_t i; for (i = 0; i < sizeof mac; i++) p[i] = 0; }
    free(key); free(alg); free(h64); free(p64); free(s64); free(token);
    jwt_release_args(ctx, vals, args.count);
    return rc;
}

int flat_native_jwt_verify(FlatNativeCtx *ctx) {
    char buf[4096];
    JwtArgs args;
    FlatValue vals[3];
    unsigned char *key = NULL, *actual = NULL;
    size_t key_len = 0, actual_len = 0, i;
    char *token = NULL, *alg = NULL, *header_alg = NULL;
    JwtDecoded decoded;
    char why[64];
    int provider_code = 0;
    int valid = 0, rc = -1, decoded_ready = 0;
    memset(vals, 0, sizeof vals);
    if (!ctx || !ctx->inner || !ctx->out) return -1;
    ctx->panic_detail[0] = '\0';
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (jwt_split_args(buf, &args) != 0 || args.count != 3 || jwt_parse_values(ctx, &args, vals) != 0)
        return jwt_fail(ctx, "jwt.verify.args");
    if (jwt_value_cstr(ctx, &vals[0], &token) != 0 ||
        jwt_value_bytes(ctx, &vals[1], &key, &key_len) != 0 ||
        jwt_get_alg(ctx, &vals[2], &alg) != 0) goto done;
    if ((jwt_min_key_len(alg) && key_len < jwt_min_key_len(alg)) || strlen(token) > JWT_TOKEN_MAX ||
        jwt_decode_parts(ctx, token, strlen(token), &decoded) != 0) goto done;
    decoded_ready = 1;
    if (jwt_header_alg(ctx, &decoded.header, &header_alg) != 0) goto done;
    if (strcmp(header_alg, alg) != 0) goto done;
    why[0] = '\0';
    if (flat_enc_decode("base64url", decoded.signature, decoded.signature_len,
                        &actual, &actual_len, why, sizeof why) != 0 ||
        actual_len > FLAT_JWT_SIGNATURE_MAX) goto done;
    {
        size_t canonical_len = 0;
        char *canonical = flat_enc_base64url_encode(actual, actual_len, &canonical_len);
        int canonical_ok = canonical && canonical_len == decoded.signature_len &&
                           memcmp(canonical, decoded.signature, canonical_len) == 0;
        free(canonical);
        if (!canonical_ok) goto done;
    }
    {
        FlatValue unsupported;
        if (flat_obj_get(ctx->coll, decoded.header.u.coll_id, "crit", &unsupported) == 0 ||
            flat_obj_get(ctx->coll, decoded.header.u.coll_id, "b64", &unsupported) == 0) goto done;
    }
    {
        FlatValue typ;
        if (flat_obj_get(ctx->coll, decoded.header.u.coll_id, "typ", &typ) == 0) {
            char *typ_s = NULL;
            if (jwt_value_cstr(ctx, &typ, &typ_s) != 0 || strcmp(typ_s, "JWT") != 0) {
                free(typ_s);
                goto done;
            }
            free(typ_s);
        }
    }
    if (flat_jwt_crypto_verify(alg, key, key_len,
                               (const unsigned char *)decoded.signing_input,
                               decoded.signing_input_len, actual, actual_len,
                               &valid, why, sizeof why, &provider_code) != 0) {
        jwt_capture_provider_error(ctx, why, provider_code);
        goto done;
    }
    if (valid && !jwt_validate_claims(ctx, &decoded.claims, &vals[2])) valid = 0;
    rc = flat_value_set_bool(ctx->out, valid);
    if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
done:
    if (rc != 0 && ctx->io_status && *ctx->io_status != FLAT_IO_ERR) *ctx->io_status = FLAT_IO_OK;
    if (key) { volatile unsigned char *p = key; for (i = 0; i < key_len; i++) p[i] = 0; }
    free(key); free(token); free(alg); free(header_alg); free(actual);
    if (decoded_ready) {
        flat_value_release(ctx->coll, ctx->pool, &decoded.header);
        flat_value_release(ctx->coll, ctx->pool, &decoded.claims);
    }
    jwt_release_args(ctx, vals, args.count);
    if (rc != 0) {
        if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_bool(ctx->out, 0);
    }
    return rc;
}

static int jwt_extract(FlatNativeCtx *ctx, int which) {
    char buf[4096], *token = NULL;
    JwtArgs args;
    FlatValue vals[1];
    size_t token_len = 0;
    JwtDecoded decoded;
    int rc = -1;
    memset(vals, 0, sizeof vals);
    if (!ctx || !ctx->inner || !ctx->out) return -1;
    ctx->panic_detail[0] = '\0';
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (jwt_split_args(buf, &args) != 0 || args.count != 1 || jwt_parse_values(ctx, &args, vals) != 0)
        return jwt_fail(ctx, "jwt.decode.args");
    if (jwt_value_cstr(ctx, &vals[0], &token) != 0) goto done;
    token_len = strlen(token);
    if (jwt_decode_parts(ctx, token, token_len, &decoded) != 0) goto done;
    if (which == 0) {
        rc = jwt_make_decode_result(ctx, &decoded.header, &decoded.claims);
        flat_value_release(ctx->coll, ctx->pool, &decoded.header);
        flat_value_release(ctx->coll, ctx->pool, &decoded.claims);
    } else if (which == 1) {
        *ctx->out = decoded.header;
        flat_value_release(ctx->coll, ctx->pool, &decoded.claims);
        if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
        rc = 0;
    } else {
        *ctx->out = decoded.claims;
        flat_value_release(ctx->coll, ctx->pool, &decoded.header);
        if (ctx->io_status) *ctx->io_status = FLAT_IO_OK;
        rc = 0;
    }
done:
    free(token);
    jwt_release_args(ctx, vals, args.count);
    if (rc != 0) return jwt_fail(ctx, "jwt.decode.invalid");
    return rc;
}

int flat_native_jwt_decode(FlatNativeCtx *ctx) { return jwt_extract(ctx, 0); }
int flat_native_jwt_header(FlatNativeCtx *ctx) { return jwt_extract(ctx, 1); }
int flat_native_jwt_claims(FlatNativeCtx *ctx) { return jwt_extract(ctx, 2); }
