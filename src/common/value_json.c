#include "flat_number.h"
#include "flat_locale.h"
#include "flat_value.h"

#include "flat_number.h"
#include <limits.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    FlatStringPool *pool;
    FlatCollectionPool *coll;
} JsonCtx;

static const char *skip_ws(const char *p) {
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

static int is_empty_trimmed(const char *s) {
    return skip_ws(s)[0] == '\0';
}

static int append_char(char *buf, size_t *pos, size_t max, char c) {
    if (*pos + 1 >= max) {
        return -1;
    }
    buf[(*pos)++] = c;
    buf[*pos] = '\0';
    return 0;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int read_u16_hex(const char **p, uint16_t *out) {
    uint16_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_value(**p);
        if (h < 0) {
            return -1;
        }
        (*p)++;
        v = (uint16_t)((v << 4) | (uint16_t)h);
    }
    *out = v;
    return 0;
}

static int append_utf8_cp(char *buf, size_t *len, size_t max, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return -1;
    }
    if (cp <= 0x7F) {
        if (*len + 1 >= max) {
            return -1;
        }
        buf[(*len)++] = (char)cp;
    } else if (cp <= 0x7FF) {
        if (*len + 2 >= max) {
            return -1;
        }
        buf[(*len)++] = (char)(0xC0 | (cp >> 6));
        buf[(*len)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        if (*len + 3 >= max) {
            return -1;
        }
        buf[(*len)++] = (char)(0xE0 | (cp >> 12));
        buf[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[(*len)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        if (*len + 4 >= max) {
            return -1;
        }
        buf[(*len)++] = (char)(0xF0 | (cp >> 18));
        buf[(*len)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[(*len)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[(*len)++] = (char)(0x80 | (cp & 0x3F));
    }
    return 0;
}

/* After '\\u', *p points at first hex digit; advances *p past the escape(s). */
static int parse_json_u_escape(const char **p, uint32_t *out_cp) {
    uint16_t hi;
    uint32_t cp;

    if (read_u16_hex(p, &hi) != 0) {
        return -1;
    }
    if (hi >= 0xD800 && hi <= 0xDBFF) {
        const char *q = *p;
        uint16_t lo;
        if (q[0] != '\\' || q[1] != 'u') {
            return -1;
        }
        q += 2;
        if (read_u16_hex(&q, &lo) != 0) {
            return -1;
        }
        if (lo < 0xDC00 || lo > 0xDFFF) {
            return -1;
        }
        cp = 0x10000u + (((uint32_t)(hi - 0xD800) << 10) | (uint32_t)(lo - 0xDC00));
        *p = q;
    } else {
        if (hi >= 0xDC00 && hi <= 0xDFFF) {
            return -1;
        }
        cp = hi;
    }
    *out_cp = cp;
    return 0;
}

static int set_str_from_bytes(FlatValue *out, FlatStringPool *pool, const char *s, size_t len) {
    if (len <= FLAT_INLINE_STR_MAX) {
        return flat_value_set_str_inline(out, s, len);
    }
    {
        uint32_t id;
        if (flat_pool_alloc_copy(pool, s, len, &id) != 0) {
            return -1;
        }
        return flat_value_set_str_ref(out, id);
    }
}

static int unescape_simple_token(const char *in, char *out, size_t out_max) {
    size_t j = 0;
    for (size_t i = 0; in[i]; i++) {
        if (in[i] == '\\' && in[i + 1]) {
            i++;
            char c = in[i];
            if (c == 'n') {
                c = '\n';
            } else if (c == 'r') {
                c = '\r';
            } else if (c == 't') {
                c = '\t';
            } else if (c == 'u') {
                const char *q = in + i + 1;
                uint32_t cp;
                if (parse_json_u_escape(&q, &cp) != 0) {
                    return -1;
                }
                if (append_utf8_cp(out, &j, out_max, cp) != 0) {
                    return -1;
                }
                i = (size_t)(q - in) - 1;
                continue;
            }
            if (j + 1 >= out_max) {
                return -1;
            }
            out[j++] = c;
            continue;
        }
        if (j + 1 >= out_max) {
            return -1;
        }
        out[j++] = in[i];
    }
    out[j] = '\0';
    return 0;
}

static int split_simple_commas(const char *line, char ***out_tokens, int *out_count) {
    char **tokens = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t i = 0;
    size_t len;

    if (!line || !out_tokens || !out_count) return -1;
    *out_tokens = NULL;
    *out_count = 0;
    len = strlen(line);
    if (len == 0) return 0;

    while (i <= len) {
        size_t start = i;
        size_t raw_len;
        char *raw = NULL;
        char *decoded = NULL;
        char *trimmed;
        size_t decoded_capacity;

        while (i < len) {
            if (line[i] == '\\' && i + 1 < len) {
                i += 2;
                continue;
            }
            if (line[i] == ',') break;
            i++;
        }
        raw_len = i - start;
        if (raw_len == SIZE_MAX) goto fail;
        raw = malloc(raw_len + 1);
        if (!raw) goto fail;
        if (raw_len) memcpy(raw, line + start, raw_len);
        raw[raw_len] = '\0';

        trimmed = raw;
        while (*trimmed && isspace((unsigned char)*trimmed)) trimmed++;
        {
            char *end = trimmed + strlen(trimmed);
            while (end > trimmed && isspace((unsigned char)end[-1])) end--;
            *end = '\0';
        }
        decoded_capacity = strlen(trimmed) + 1;
        decoded = malloc(decoded_capacity);
        if (!decoded || unescape_simple_token(trimmed, decoded, decoded_capacity) != 0) {
            free(raw);
            free(decoded);
            goto fail;
        }
        free(raw);

        if (count >= (size_t)INT_MAX) {
            free(decoded);
            goto fail;
        }
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 16;
            char **grown;
            if (next < capacity || next > SIZE_MAX / sizeof(*tokens)) {
                free(decoded);
                goto fail;
            }
            grown = realloc(tokens, next * sizeof(*tokens));
            if (!grown) {
                free(decoded);
                goto fail;
            }
            tokens = grown;
            capacity = next;
        }
        tokens[count++] = decoded;

        if (i < len && line[i] == ',') i++;
        else if (i >= len) break;
    }

    *out_tokens = tokens;
    *out_count = (int)count;
    return 0;

fail:
    while (count) free(tokens[--count]);
    free(tokens);
    return -1;
}

static void free_simple_tokens(char **tokens, int count) {
    int i;
    for (i = 0; i < count; i++) free(tokens[i]);
    free(tokens);
}

static int parse_simple_list(const char *line, FlatValue *out, FlatStringPool *pool,
                             FlatCollectionPool *coll) {
    char **tokens = NULL;
    int count = 0;
    int all_num = 1;
    int i;
    FlatValue *items = NULL;
    int rc = -1;
    uint32_t id;

    if (split_simple_commas(line, &tokens, &count) != 0) goto done;
    for (i = 0; i < count; i++) {
        if (tokens[i][0] != '\0') {
            double n;
            if (flat_parse_number_token(tokens[i], &n) != 0) {
                all_num = 0;
                break;
            }
        }
    }
    if ((size_t)count > SIZE_MAX / sizeof(*items)) goto done;
    items = count ? calloc((size_t)count, sizeof(*items)) : NULL;
    if (!items && count > 0) goto done;
    for (i = 0; i < count; i++) {
        if (all_num) {
            double n = 0;
            if (tokens[i][0] != '\0' && flat_parse_number_token(tokens[i], &n) != 0)
                goto done;
            if (flat_value_set_number(&items[i], n) != 0) goto done;
        } else {
            if (set_str_from_bytes(&items[i], pool, tokens[i], strlen(tokens[i])) != 0)
                goto done;
        }
    }
    if (count == 0) {
        if (flat_list_empty(coll, pool, &id) != 0) goto done;
        rc = flat_value_set_list(out, id);
        goto done;
    }
    if (flat_list_build(coll, pool, items, count, &id) != 0) goto done;
    rc = flat_value_set_list(out, id);
done:
    free(items);
    free_simple_tokens(tokens, count);
    return rc;
}

static int parse_simple_bools(const char *line, FlatValue *out, FlatStringPool *pool,
                              FlatCollectionPool *coll, int io_panic_cancel) {
    char **tokens = NULL;
    int count = 0;
    int i;
    FlatValue *items = NULL;
    int rc = -1;
    uint32_t id;

    if (split_simple_commas(line, &tokens, &count) != 0) goto done;
    if ((size_t)count > SIZE_MAX / sizeof(*items)) goto done;
    items = count ? calloc((size_t)count, sizeof(*items)) : NULL;
    if (!items && count > 0) goto done;
    for (i = 0; i < count; i++) {
        int b = 0;
        if (tokens[i][0] == '\0') {
            b = 0;
        } else if (io_panic_cancel && flat_parse_bool_cancel_token(tokens[i])) {
            rc = -2;
            goto done;
        } else if (flat_parse_bool_token(tokens[i], &b) != 0) {
            goto done;
        }
        if (flat_value_set_bool(&items[i], b) != 0) goto done;
    }
    if (count == 0) {
        if (flat_list_empty(coll, pool, &id) != 0) goto done;
        rc = flat_value_set_list(out, id);
        goto done;
    }
    if (flat_list_build(coll, pool, items, count, &id) != 0) goto done;
    rc = flat_value_set_list(out, id);
done:
    free(items);
    free_simple_tokens(tokens, count);
    return rc;
}

static int parse_json_string_at(JsonCtx *ctx, FlatValue *out) {
    size_t len = 0;
    size_t input_len;
    char *buf;
    const char *p = ctx->p;
    int rc = -1;

    if (*p != '"') return -1;
    input_len = strlen(p + 1);
    if (input_len == SIZE_MAX) return -1;
    buf = malloc(input_len + 1);
    if (!buf) return -1;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            {
                char c = *p++;
                if (c == 'n') c = '\n';
                else if (c == 'r') c = '\r';
                else if (c == 't') c = '\t';
                else if (c == 'u') {
                    uint32_t cp;
                    if (parse_json_u_escape(&p, &cp) != 0 ||
                        append_utf8_cp(buf, &len, input_len + 1, cp) != 0) goto done;
                    continue;
                } else if (c != '"' && c != '\\' && c != '/') {
                    goto done;
                }
                if (len + 1 >= input_len + 1) goto done;
                buf[len++] = c;
            }
            continue;
        }
        if (len + 1 >= input_len + 1) goto done;
        buf[len++] = *p++;
    }
    if (*p != '"') goto done;
    p++;
    buf[len] = '\0';
    ctx->p = p;
    rc = set_str_from_bytes(out, ctx->pool, buf, len);
done:
    free(buf);
    return rc;
}

/* JSON integer tokens are kept as exact FlatL whole numbers. Routing them
 * through double would silently round values above 2^53. Decimal/exponent
 * tokens retain the existing F64 JSON-number behavior. */
static int parse_json_integer_token(const char *token, FlatValue *out) {
    const char *p = token;
    char *end = NULL;
    int negative = 0;

    if (!token || !out) return -1;
    if (*p == '-') { negative = 1; ++p; }
    if (!*p) return -1;
    if (*p == '0') {
        ++p;
        if (*p != '\0') return -1; /* JSON forbids leading zeroes. */
    } else {
        const char *digits = p;
        if (*p < '1' || *p > '9') return -1;
        while (*p >= '0' && *p <= '9') ++p;
        if (*p != '\0' || p == digits) return -1;
    }

    /* Preserve the sign bit of JSON -0 rather than normalizing it to integer 0. */
    if (negative && token[1] == '0') {
        flat_number_set_decimal_f64(out, -0.0);
        return 0;
    }
    errno = 0;
    if (negative) {
        long long value = strtoll(token, &end, 10);
        if (errno == ERANGE || end == token || *end) return -1;
        flat_number_set_whole_i64(out, (int64_t)value);
    } else {
        unsigned long long value = strtoull(token, &end, 10);
        if (errno == ERANGE || end == token || *end) return -1;
        flat_number_set_whole_u64(out, (uint64_t)value);
    }
    return 0;
}

static int parse_json_number_at(JsonCtx *ctx, FlatValue *out) {
    char *token;
    size_t i = 0;
    const char *p = ctx->p;
    double n;
    int has_fraction_or_exponent = 0;
    int rc = -1;

    while (p[i] && (isdigit((unsigned char)p[i]) || p[i] == '-' || p[i] == '+' || p[i] == '.' ||
                          p[i] == 'e' || p[i] == 'E')) {
        if (i == SIZE_MAX - 1) return -1;
        if (p[i] == '.' || p[i] == 'e' || p[i] == 'E') has_fraction_or_exponent = 1;
        ++i;
    }
    if (i == 0) return -1;
    token = malloc(i + 1);
    if (!token) return -1;
    memcpy(token, p, i);
    token[i] = '\0';

    if (!has_fraction_or_exponent) {
        rc = parse_json_integer_token(token, out);
    } else if (flat_parse_number_token(token, &n) == 0) {
        rc = flat_value_set_number(out, n);
    }
    if (rc == 0) ctx->p = p + i;
    free(token);
    return rc;
}

static int parse_value_at(JsonCtx *ctx, FlatValue *out, int depth);

static int parse_json_array_at(JsonCtx *ctx, FlatValue *out, int depth) {
    FlatValue *items = NULL;
    int cap = 0;
    int count = 0;
    int i;
    int rc = -1;

    if (depth > FLAT_JSON_MAX_DEPTH || *ctx->p != '[') {
        return -1;
    }
    ctx->p++;
    ctx->p = skip_ws(ctx->p);
    if (*ctx->p == ']') {
        uint32_t id;
        ctx->p++;
        if (flat_list_empty(ctx->coll, ctx->pool, &id) != 0) return -1;
        return flat_value_set_list(out, id);
    }
    for (;;) {
        FlatValue el;
        if (count >= cap) {
            int ncap;
            FlatValue *g;
            if (count == INT_MAX) goto done;
            ncap = cap ? (cap > INT_MAX / 2 ? INT_MAX : cap * 2) : 4;
            if (ncap <= cap || (size_t)ncap > SIZE_MAX / sizeof(*items)) goto done;
            g = items ? realloc(items, (size_t)ncap * sizeof(*items))
                      : malloc((size_t)ncap * sizeof(*items));
            if (!g) goto done;
            items = g;
            cap = ncap;
        }
        ctx->p = skip_ws(ctx->p);
        if (parse_value_at(ctx, &el, depth + 1) != 0) goto done;
        /* Keep nested collections/string refs alive while later siblings are parsed. */
        flat_value_retain(ctx->coll, ctx->pool, &el);
        items[count++] = el;
        ctx->p = skip_ws(ctx->p);
        if (*ctx->p == ',') {
            ctx->p++;
            ctx->p = skip_ws(ctx->p);
            if (*ctx->p == ']') goto done;
            continue;
        }
        if (*ctx->p == ']') {
            ctx->p++;
            break;
        }
        goto done;
    }
    {
        uint32_t id;
        if (flat_list_build(ctx->coll, ctx->pool, items, count, &id) != 0) goto done;
        if (flat_value_set_list(out, id) != 0) goto done;
        rc = 0;
    }
done:
    for (i = 0; i < count; i++) flat_value_release(ctx->coll, ctx->pool, &items[i]);
    free(items);
    return rc;
}

static int parse_json_object_at(JsonCtx *ctx, FlatValue *out, int depth) {
    char (*keys)[FLAT_OBJ_KEY_MAX + 1] = NULL;
    FlatValue *vals = NULL;
    int count = 0;
    int cap = 0;
    int i;
    int rc = -1;

    if (depth > FLAT_JSON_MAX_DEPTH || *ctx->p != '{') return -1;
    ctx->p++;
    ctx->p = skip_ws(ctx->p);
    if (*ctx->p == '}') {
        uint32_t id;
        ctx->p++;
        return flat_obj_empty(ctx->coll, ctx->pool, &id) == 0 ? flat_value_set_object(out, id) : -1;
    }
    for (;;) {
        FlatValue keyval;
        char keybuf[FLAT_OBJ_KEY_MAX + 1];
        size_t klen;

        ctx->p = skip_ws(ctx->p);
        if (parse_json_string_at(ctx, &keyval) != 0) goto done;
        if (keyval.tag != VAL_STR_INLINE && keyval.tag != VAL_STR_REF) goto done;
        if (flat_value_get_cstr(&keyval, ctx->pool, keybuf, sizeof keybuf) != 0) goto done;
        klen = strlen(keybuf);
        if (klen > FLAT_OBJ_KEY_MAX) goto done;
        ctx->p = skip_ws(ctx->p);
        if (*ctx->p != ':') goto done;
        ctx->p++;
        ctx->p = skip_ws(ctx->p);
        if (count == cap) {
            int ncap;
            char (*new_keys)[FLAT_OBJ_KEY_MAX + 1];
            FlatValue *new_vals;
            if (count == INT_MAX) goto done;
            ncap = cap ? (cap > INT_MAX / 2 ? INT_MAX : cap * 2) : 8;
            if (ncap <= cap || (size_t)ncap > SIZE_MAX / sizeof *keys ||
                (size_t)ncap > SIZE_MAX / sizeof *vals) goto done;
            new_keys = realloc(keys, (size_t)ncap * sizeof *keys);
            if (!new_keys) goto done;
            keys = new_keys;
            new_vals = realloc(vals, (size_t)ncap * sizeof *vals);
            if (!new_vals) goto done;
            vals = new_vals;
            cap = ncap;
        }
        if (parse_value_at(ctx, &vals[count], depth + 1) != 0) goto done;
        /* Keep each child alive until the complete object has been assembled. */
        flat_value_retain(ctx->coll, ctx->pool, &vals[count]);
        memcpy(keys[count], keybuf, klen + 1);
        count++;
        ctx->p = skip_ws(ctx->p);
        if (*ctx->p == ',') {
            ctx->p++;
            ctx->p = skip_ws(ctx->p);
            if (*ctx->p == '}') goto done;
            continue;
        }
        if (*ctx->p == '}') {
            ctx->p++;
            break;
        }
        goto done;
    }
    {
        uint32_t id;
        rc = flat_obj_build(ctx->coll, ctx->pool, keys, vals, count, &id);
        if (rc == 0) rc = flat_value_set_object(out, id);
    }
done:
    for (i = 0; i < count; i++) flat_value_release(ctx->coll, ctx->pool, &vals[i]);
    free(keys);
    free(vals);
    return rc;
}

static int parse_value_at(JsonCtx *ctx, FlatValue *out, int depth) {
    const char *p;

    ctx->p = skip_ws(ctx->p);
    p = ctx->p;
    if (*p == '"') {
        return parse_json_string_at(ctx, out);
    }
    if (*p == '[') {
        return parse_json_array_at(ctx, out, depth);
    }
    if (*p == '{') {
        return parse_json_object_at(ctx, out, depth);
    }
    if (strncmp(p, "true", 4) == 0 && !isalnum((unsigned char)p[4]) && p[4] != '_') {
        ctx->p = p + 4;
        return flat_value_set_bool(out, 1);
    }
    if (strncmp(p, "false", 5) == 0 && !isalnum((unsigned char)p[5]) && p[5] != '_') {
        ctx->p = p + 5;
        return flat_value_set_bool(out, 0);
    }
    if (strncmp(p, "null", 4) == 0 && !isalnum((unsigned char)p[4]) && p[4] != '_') {
        ctx->p = p + 4;
        return flat_value_set_null(out);
    }
    if (*p == '-' || isdigit((unsigned char)*p)) {
        return parse_json_number_at(ctx, out);
    }
    return -1;
}

static int parse_json_document(const char *s, FlatValue *out, FlatStringPool *pool,
                               FlatCollectionPool *coll, int expect_object) {
    JsonCtx ctx;
    FlatValue v;

    if (!s || !out || !coll) {
        return -1;
    }
    ctx.p = skip_ws(s);
    ctx.pool = pool;
    ctx.coll = coll;
    if (parse_value_at(&ctx, &v, 0) != 0) {
        return -1;
    }
    ctx.p = skip_ws(ctx.p);
    if (*ctx.p != '\0') {
        return -1;
    }
    if (expect_object && v.tag != VAL_OBJECT) {
        return -1;
    }
    *out = v;
    return 0;
}

int flat_json_parse(const char *s, FlatValue *out, FlatStringPool *pool, FlatCollectionPool *coll) {
    if (is_empty_trimmed(s)) {
        return flat_value_set_null(out);
    }
    return parse_json_document(s, out, pool, coll, 0);
}

int flat_json_parse_list(const char *s, FlatValue *out, FlatStringPool *pool,
                         FlatCollectionPool *coll) {
    const char *t;

    if (!out || !coll) {
        return -1;
    }
    t = skip_ws(s);
    if (*t == '\0') {
        uint32_t id;
        return flat_list_empty(coll, pool, &id) == 0 ? flat_value_set_list(out, id) : -1;
    }
    if (*t == '[') {
        FlatValue v;
        if (parse_json_document(s, &v, pool, coll, 0) != 0 || v.tag != VAL_LIST) {
            return -1;
        }
        *out = v;
        return 0;
    }
    return parse_simple_list(t, out, pool, coll);
}

int flat_json_parse_object(const char *s, FlatValue *out, FlatStringPool *pool,
                           FlatCollectionPool *coll) {
    const char *t;

    if (!out || !coll) {
        return -1;
    }
    t = skip_ws(s);
    if (*t == '\0') {
        uint32_t id;
        return flat_obj_empty(coll, pool, &id) == 0 ? flat_value_set_object(out, id) : -1;
    }
    if (*t != '{') {
        return -1;
    }
    return parse_json_document(s, out, pool, coll, 1);
}

int flat_json_parse_bools(const char *s, FlatValue *out, FlatStringPool *pool,
                          FlatCollectionPool *coll) {
    const char *t;

    if (!out || !coll) {
        return -1;
    }
    t = skip_ws(s);
    if (*t == '\0') {
        uint32_t id;
        return flat_list_empty(coll, pool, &id) == 0 ? flat_value_set_list(out, id) : -1;
    }
    if (*t == '[') {
        FlatValue v;
        int i;
        int len;
        if (parse_json_document(s, &v, pool, coll, 0) != 0 || v.tag != VAL_LIST) {
            return -1;
        }
        if (flat_list_len(coll, v.u.coll_id, &len) != 0) {
            return -1;
        }
        for (i = 0; i < len; i++) {
            FlatValue el;
            if (flat_list_get(coll, v.u.coll_id, i, &el) != 0 || el.tag != VAL_BOOL) {
                return -1;
            }
        }
        *out = v;
        return 0;
    }
    return parse_simple_bools(t, out, pool, coll, 0);
}

int flat_json_parse_bools_io(const char *s, FlatValue *out, FlatStringPool *pool,
                             FlatCollectionPool *coll) {
    const char *t;

    if (!out || !coll) {
        return -1;
    }
    t = skip_ws(s);
    if (*t == '\0') {
        uint32_t id;
        return flat_list_empty(coll, pool, &id) == 0 ? flat_value_set_list(out, id) : -1;
    }
    if (*t == '[') {
        return flat_json_parse_bools(s, out, pool, coll);
    }
    return parse_simple_bools(t, out, pool, coll, 1);
}

static int json_escape_append(char *buf, size_t *pos, size_t max, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            if (append_char(buf, pos, max, '\\') != 0) {
                return -1;
            }
        }
        if (c == '\n') {
            if (append_char(buf, pos, max, '\\') != 0 || append_char(buf, pos, max, 'n') != 0) {
                return -1;
            }
            continue;
        }
        if (c == '\r') {
            if (append_char(buf, pos, max, '\\') != 0 || append_char(buf, pos, max, 'r') != 0) {
                return -1;
            }
            continue;
        }
        if (c == '\t') {
            if (append_char(buf, pos, max, '\\') != 0 || append_char(buf, pos, max, 't') != 0) {
                return -1;
            }
            continue;
        }
        if (append_char(buf, pos, max, (char)c) != 0) {
            return -1;
        }
    }
    return 0;
}

static int json_escape_fprint(FILE *out, const char *s, size_t len) {
    size_t i;
    if (!out || (!s && len)) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') {
            if (fputc('\\', out) == EOF || fputc((int)c, out) == EOF) {
                return -1;
            }
            continue;
        }
        if (c == '\n') {
            if (fputc('\\', out) == EOF || fputc('n', out) == EOF) {
                return -1;
            }
            continue;
        }
        if (c == '\r') {
            if (fputc('\\', out) == EOF || fputc('r', out) == EOF) {
                return -1;
            }
            continue;
        }
        if (c == '\t') {
            if (fputc('\\', out) == EOF || fputc('t', out) == EOF) {
                return -1;
            }
            continue;
        }
        if (fputc((int)c, out) == EOF) {
            return -1;
        }
    }
    return 0;
}

static int stringify_value(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                           char *buf, size_t *pos, size_t max, int depth);

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int stringify_object(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                            char *buf, size_t *pos, size_t max, int depth) {
    int len = 0;
    int i;
    const char **keys = NULL;
    int rc = -1;

    if (depth > FLAT_JSON_MAX_DEPTH || flat_obj_len(coll, v->u.coll_id, &len) != 0 || len < 0)
        return -1;
    if (len > 0) {
        if ((size_t)len > SIZE_MAX / sizeof *keys) return -1;
        keys = malloc((size_t)len * sizeof *keys);
        if (!keys) return -1;
    }
    for (i = 0; i < len; i++) {
        if (flat_obj_entry_at(coll, v->u.coll_id, i, &keys[i], NULL) != 0) goto done;
    }
    qsort(keys, (size_t)len, sizeof keys[0], cmp_str);
    if (append_char(buf, pos, max, '{') != 0) goto done;
    for (i = 0; i < len; i++) {
        FlatValue val;
        if (i > 0 && append_char(buf, pos, max, ',') != 0) goto done;
        if (append_char(buf, pos, max, '"') != 0 ||
            json_escape_append(buf, pos, max, keys[i], strlen(keys[i])) != 0 ||
            append_char(buf, pos, max, '"') != 0 || append_char(buf, pos, max, ':') != 0)
            goto done;
        if (flat_obj_get(coll, v->u.coll_id, keys[i], &val) != 0 ||
            stringify_value(&val, pool, coll, buf, pos, max, depth + 1) != 0) goto done;
    }
    rc = append_char(buf, pos, max, '}');
done:
    free(keys);
    return rc;
}

static int stringify_array(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                           char *buf, size_t *pos, size_t max, int depth) {
    int len = 0;
    int i;

    if (depth > FLAT_JSON_MAX_DEPTH) {
        return -1;
    }
    if (flat_list_len(coll, v->u.coll_id, &len) != 0) {
        return -1;
    }
    if (append_char(buf, pos, max, '[') != 0) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        FlatValue el;
        if (i > 0 && append_char(buf, pos, max, ',') != 0) {
            return -1;
        }
        if (flat_list_get(coll, v->u.coll_id, i, &el) != 0) {
            return -1;
        }
        if (stringify_value(&el, pool, coll, buf, pos, max, depth + 1) != 0) {
            return -1;
        }
    }
    return append_char(buf, pos, max, ']');
}

static int stringify_value(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                           char *buf, size_t *pos, size_t max, int depth) {
    char tmp[128];
    size_t slen;

    if (!v) {
        return -1;
    }
    switch (v->tag) {
    case VAL_NULL:
        return append_char(buf, pos, max, 'n') || append_char(buf, pos, max, 'u') ||
               append_char(buf, pos, max, 'l') || append_char(buf, pos, max, 'l');
    case VAL_BOOL:
        if (v->u.boolean) {
            return append_char(buf, pos, max, 't') || append_char(buf, pos, max, 'r') ||
                   append_char(buf, pos, max, 'u') || append_char(buf, pos, max, 'e');
        }
        return append_char(buf, pos, max, 'f') || append_char(buf, pos, max, 'a') ||
               append_char(buf, pos, max, 'l') || append_char(buf, pos, max, 's') ||
               append_char(buf, pos, max, 'e');
    case VAL_NUMBER:
        if (flat_number_format_decimal_string(v, tmp, sizeof tmp) != 0) return -1;
        for (size_t i = 0; tmp[i]; i++) {
            if (append_char(buf, pos, max, tmp[i]) != 0) {
                return -1;
            }
        }
        return 0;
    case VAL_STR_INLINE:
        if (append_char(buf, pos, max, '"') != 0) {
            return -1;
        }
        if (json_escape_append(buf, pos, max, v->u.ins.bytes, v->u.ins.len) != 0) {
            return -1;
        }
        return append_char(buf, pos, max, '"');
    case VAL_STR_REF: {
        const uint8_t *p = flat_pool_read(pool, v->u.ref_id, &slen);
        if (!p) {
            return -1;
        }
        if (append_char(buf, pos, max, '"') != 0) {
            return -1;
        }
        if (json_escape_append(buf, pos, max, (const char *)p, slen) != 0) {
            return -1;
        }
        return append_char(buf, pos, max, '"');
    }
    case VAL_LIST:
        return stringify_array(v, pool, coll, buf, pos, max, depth);
    case VAL_OBJECT:
        return stringify_object(v, pool, coll, buf, pos, max, depth);
    default:
        return -1;
    }
}

static int stringify_value_fprint(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                                  FILE *out, int depth);

static int stringify_object_fprint(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                                   FILE *out, int depth) {
    int len = 0;
    int i;
    const char **keys = NULL;
    int rc = -1;

    if (!out || depth > FLAT_JSON_MAX_DEPTH || flat_obj_len(coll, v->u.coll_id, &len) != 0 || len < 0)
        return -1;
    if (len > 0) {
        if ((size_t)len > SIZE_MAX / sizeof *keys) return -1;
        keys = malloc((size_t)len * sizeof *keys);
        if (!keys) return -1;
    }
    for (i = 0; i < len; i++) {
        if (flat_obj_entry_at(coll, v->u.coll_id, i, &keys[i], NULL) != 0) goto done;
    }
    qsort(keys, (size_t)len, sizeof keys[0], cmp_str);
    if (fputc('{', out) == EOF) goto done;
    for (i = 0; i < len; i++) {
        FlatValue val;
        if (i > 0 && fputc(',', out) == EOF) goto done;
        if (fputc('"', out) == EOF || json_escape_fprint(out, keys[i], strlen(keys[i])) != 0 ||
            fputc('"', out) == EOF || fputc(':', out) == EOF) goto done;
        if (flat_obj_get(coll, v->u.coll_id, keys[i], &val) != 0 ||
            stringify_value_fprint(&val, pool, coll, out, depth + 1) != 0) goto done;
    }
    rc = fputc('}', out) == EOF ? -1 : 0;
done:
    free(keys);
    return rc;
}

static int stringify_array_fprint(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                                  FILE *out, int depth) {
    int len = 0;
    int i;

    if (!out || depth > FLAT_JSON_MAX_DEPTH) {
        return -1;
    }
    if (flat_list_len(coll, v->u.coll_id, &len) != 0) {
        return -1;
    }
    if (fputc('[', out) == EOF) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        FlatValue el;
        if (i > 0 && fputc(',', out) == EOF) {
            return -1;
        }
        if (flat_list_get(coll, v->u.coll_id, i, &el) != 0) {
            return -1;
        }
        if (stringify_value_fprint(&el, pool, coll, out, depth + 1) != 0) {
            return -1;
        }
    }
    return fputc(']', out) == EOF ? -1 : 0;
}

static int stringify_value_fprint(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                                  FILE *out, int depth) {
    size_t slen;

    if (!v || !out) {
        return -1;
    }
    switch (v->tag) {
    case VAL_NULL:
        return fputs("null", out) == EOF ? -1 : 0;
    case VAL_BOOL:
        return fputs(v->u.boolean ? "true" : "false", out) == EOF ? -1 : 0;
    case VAL_NUMBER:
        flat_number_fprint_decimal(out, v);
        return 0;
    case VAL_STR_INLINE:
        if (fputc('"', out) == EOF) {
            return -1;
        }
        if (json_escape_fprint(out, v->u.ins.bytes, v->u.ins.len) != 0) {
            return -1;
        }
        return fputc('"', out) == EOF ? -1 : 0;
    case VAL_STR_REF: {
        const uint8_t *p = flat_pool_read(pool, v->u.ref_id, &slen);
        if (!p) {
            return -1;
        }
        if (fputc('"', out) == EOF) {
            return -1;
        }
        if (json_escape_fprint(out, (const char *)p, slen) != 0) {
            return -1;
        }
        return fputc('"', out) == EOF ? -1 : 0;
    }
    case VAL_LIST:
        return stringify_array_fprint(v, pool, coll, out, depth);
    case VAL_OBJECT:
        return stringify_object_fprint(v, pool, coll, out, depth);
    default:
        return -1;
    }
}

int flat_json_stringify(const FlatValue *v, FlatStringPool *pool, FlatCollectionPool *coll,
                        char *out, size_t out_size) {
    size_t pos = 0;

    if (!out || out_size == 0) {
        return -1;
    }
    out[0] = '\0';
    if (stringify_value(v, pool, coll, out, &pos, out_size, 0) != 0) {
        return -1;
    }
    return 0;
}

static int json_values_equal_at(const FlatValue *a, const FlatValue *b,
                                FlatStringPool *pool, FlatCollectionPool *coll,
                                int depth) {
    int a_len = 0;
    int b_len = 0;
    int i;

    if (!a || !b || depth > FLAT_JSON_MAX_DEPTH || a->tag != b->tag) {
        return 0;
    }

    if (a->tag == VAL_LIST) {
        if (flat_list_len(coll, a->u.coll_id, &a_len) != 0 ||
            flat_list_len(coll, b->u.coll_id, &b_len) != 0 || a_len != b_len) {
            return 0;
        }
        for (i = 0; i < a_len; i++) {
            FlatValue av;
            FlatValue bv;
            if (flat_list_get(coll, a->u.coll_id, i, &av) != 0 ||
                flat_list_get(coll, b->u.coll_id, i, &bv) != 0 ||
                !json_values_equal_at(&av, &bv, pool, coll, depth + 1)) {
                return 0;
            }
        }
        return 1;
    }

    if (a->tag == VAL_OBJECT) {
        if (flat_obj_len(coll, a->u.coll_id, &a_len) != 0 ||
            flat_obj_len(coll, b->u.coll_id, &b_len) != 0 || a_len != b_len) {
            return 0;
        }
        for (i = 0; i < a_len; i++) {
            const char *key = NULL;
            FlatValue av;
            FlatValue bv;
            if (flat_obj_entry_at(coll, a->u.coll_id, i, &key, &av) != 0 ||
                !key || flat_obj_get(coll, b->u.coll_id, key, &bv) != 0 ||
                !json_values_equal_at(&av, &bv, pool, coll, depth + 1)) {
                return 0;
            }
        }
        return 1;
    }

    return flat_value_equals(a, b, pool);
}

int flat_json_values_structural_equal(const FlatValue *a, const FlatValue *b, FlatStringPool *pool,
                                      FlatCollectionPool *coll) {
    if (!a || !b || (a->tag != VAL_LIST && a->tag != VAL_OBJECT) ||
        (b->tag != VAL_LIST && b->tag != VAL_OBJECT)) {
        return 0;
    }
    return json_values_equal_at(a, b, pool, coll, 0);
}

int flat_json_list_is_homogeneous_numbers(const FlatCollectionPool *coll, uint32_t list_id) {
    int len = 0;
    int i;
    if (flat_list_len(coll, list_id, &len) != 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        FlatValue el;
        if (flat_list_get(coll, list_id, i, &el) != 0 || el.tag != VAL_NUMBER) {
            return 0;
        }
    }
    return 1;
}

int flat_json_list_is_homogeneous_strings(const FlatCollectionPool *coll, uint32_t list_id) {
    int len = 0;
    int i;
    if (flat_list_len(coll, list_id, &len) != 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        FlatValue el;
        if (flat_list_get(coll, list_id, i, &el) != 0 ||
            (el.tag != VAL_STR_INLINE && el.tag != VAL_STR_REF)) {
            return 0;
        }
    }
    return 1;
}

int flat_json_fprint_list_io(FILE *out, const FlatValue *v, FlatStringPool *pool,
                             FlatCollectionPool *coll) {
    int len = 0;
    int i;

    if (!v || v->tag != VAL_LIST || !coll || !out) {
        return -1;
    }
    if (flat_list_len(coll, v->u.coll_id, &len) != 0) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    if (flat_json_list_is_homogeneous_numbers(coll, v->u.coll_id)) {
        for (i = 0; i < len; i++) {
            FlatValue el;
            if (flat_list_get(coll, v->u.coll_id, i, &el) != 0) {
                return -1;
            }
            if (i > 0 && fputc(',', out) == EOF) {
                return -1;
            }
            flat_number_fprint_decimal(out, &el);
        }
        return 0;
    }
    if (flat_json_list_is_homogeneous_strings(coll, v->u.coll_id)) {
        for (i = 0; i < len; i++) {
            FlatValue el;
            size_t slen = 0;
            const char *sp = NULL;

            if (flat_list_get(coll, v->u.coll_id, i, &el) != 0) {
                return -1;
            }
            if (el.tag == VAL_STR_INLINE) {
                sp = el.u.ins.bytes;
                slen = el.u.ins.len;
            } else if (el.tag == VAL_STR_REF) {
                const uint8_t *p = flat_pool_read(pool, el.u.ref_id, &slen);
                if (!p) {
                    return -1;
                }
                sp = (const char *)p;
            } else {
                return -1;
            }
            if (i > 0 && fputc(',', out) == EOF) {
                return -1;
            }
            if (fputc('"', out) == EOF) {
                return -1;
            }
            if (json_escape_fprint(out, sp, slen) != 0) {
                return -1;
            }
            if (fputc('"', out) == EOF) {
                return -1;
            }
        }
        return 0;
    }
    return stringify_value_fprint(v, pool, coll, out, 0);
}

int flat_json_fprint_object_io(FILE *out, const FlatValue *v, FlatStringPool *pool,
                               FlatCollectionPool *coll) {
    if (!v || v->tag != VAL_OBJECT || !out) {
        return -1;
    }
    return stringify_value_fprint(v, pool, coll, out, 0);
}

int flat_json_fprint_null_io(FILE *out) {
    fputs("null", out);
    return 0;
}
