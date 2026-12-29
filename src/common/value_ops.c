#include "flat_list_typed.h"
#include "flat_locale.h"
#include "flat_lit.h"
#include "flat_native.h"
#include "flat_number.h"
#include "flat_obj_path.h"
#include "flat_schema.h"
#include "flat_str.h"
#include "flat_value.h"
#include "flat_runtime_limits.h"
#include "flat_slot_type.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    char *e = s + strlen(s) - 1;
    while (e > s && isspace((unsigned char)*e)) {
        *e-- = '\0';
    }
    return s;
}

static int find_var_index(const char *name, int var_count, const char (*names)[64]) {
    int i;
    for (i = 0; i < var_count; i++) {
        if (strcmp(names[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

static int parse_quoted_payload(const char *start, char *out, size_t out_max, size_t *out_len) {
    char q;
    size_t i = 0;
    const char *p = start;
    if (!p || !out || out_max == 0 || (*p != '\'' && *p != '"')) {
        return -1;
    }
    q = *p++;
    while (*p && *p != q) {
        unsigned char ch = (unsigned char)*p++;
        if (ch == '\\' && *p) {
            unsigned char escaped = (unsigned char)*p;
            if (escaped == (unsigned char)q || escaped == '\\') {
                ch = escaped;
                p++;
            } else if (escaped == 'n' || escaped == 'r' || escaped == 't') {
                ch = escaped == 'n' ? '\n' : (escaped == 'r' ? '\r' : '\t');
                p++;
            } /* Unknown escapes retain the backslash for path compatibility. */
        }
        if (i + 1 >= out_max) {
            return -1;
        }
        out[i++] = (char)ch;
    }
    if (*p != q) {
        return -1;
    }
    out[i] = '\0';
    if (out_len) {
        *out_len = i;
    }
    return 0;
}

static int try_parse_number(const char *s, double *out) {
    char *end = NULL;
    double v;
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return -1;
    }
    v = flat_strtod(s, &end);
    if (end == s || (end && *end != '\0')) {
        return -1;
    }
    if (v != v || v > 1e308 || v < -1e308) {
        return -1;
    }
    *out = v;
    return 0;
}

static int parse_ref_call(const char *rhs, FlatValue *out, FlatStringPool *pool) {
    const char *p = rhs;
    char stack[512];
    char *buf = stack;
    size_t cap = sizeof stack;
    size_t len = 0;
    uint32_t id;
    const char *qstart;
    char q;
    int ok;

    if (strncmp(p, "__ref__(", 8) != 0) {
        return -1;
    }
    p += 8;
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    qstart = p;
    if (*p != '\'' && *p != '"') {
        return -1;
    }
    q = *p++;
    while (*p && *p != q) {
        if (len + 2 >= cap) {
            size_t ncap = cap * 2;
            char *grown = buf == stack ? malloc(ncap) : realloc(buf, ncap);
            if (!grown) {
                if (buf != stack) {
                    free(buf);
                }
                return -1;
            }
            if (buf == stack) {
                memcpy(grown, stack, len);
            }
            buf = grown;
            cap = ncap;
        }
        buf[len++] = *p++;
    }
    if (*p != q) {
        ok = -1;
        goto done;
    }
    if (flat_pool_alloc_copy(pool, buf, len, &id) != 0) {
        ok = -1;
        goto done;
    }
    ok = flat_value_set_str_ref(out, id);

done:
    if (buf != stack) {
        free(buf);
    }
    (void)qstart;
    return ok;
}

static const char *skip_ws(const char *p) {
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

static int parse_ident(const char **p, char *out, size_t out_max) {
    const char *s = *p;
    size_t n = 0;

    if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || *s == '_')) {
        return -1;
    }
    while ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') ||
           *s == '_') {
        if (n + 1 >= out_max) {
            return -1;
        }
        out[n++] = *s++;
    }
    out[n] = '\0';
    *p = s;
    return 0;
}

static int flat_value_parse_at(const char **p, FlatValue *out, FlatStringPool *pool,
                               FlatCollectionPool *coll, FlatValue *vars, int var_count,
                               const char (*var_names)[64]);

static int parse_list_literal(const char **p, FlatValue *out, FlatStringPool *pool,
                              FlatCollectionPool *coll, FlatValue *vars, int var_count,
                              const char (*var_names)[64]) {
    FlatValue *items = NULL;
    int count = 0;
    int cap = 0;
    uint32_t id;

    *p = skip_ws(*p);
    if (**p != '[') {
        return -1;
    }
    (*p)++;
    for (;;) {
        *p = skip_ws(*p);
        if (**p == ']') {
            (*p)++;
            break;
        }
        if (count >= cap) {
            int ncap = cap ? cap * 2 : 4;
            FlatValue *grown = items ? realloc(items, (size_t)ncap * sizeof(FlatValue))
                                     : malloc((size_t)ncap * sizeof(FlatValue));
            if (!grown) {
                free(items);
                return -1;
            }
            items = grown;
            cap = ncap;
        }
        if (flat_value_parse_at(p, &items[count], pool, coll, vars, var_count, var_names) != 0) {
            int j;
            for (j = 0; j < count; j++) {
                flat_value_release(coll, pool, &items[j]);
            }
            free(items);
            return -1;
        }
        /* Keep earlier siblings alive until this list is built (flat_list_empty reaps unbound). */
        flat_value_retain(coll, pool, &items[count]);
        count++;
        *p = skip_ws(*p);
        if (**p == ',') {
            (*p)++;
            continue;
        }
        if (**p == ']') {
            (*p)++;
            break;
        }
        free(items);
        return -1;
    }
    if (!coll) {
        free(items);
        return -1;
    }
    if (flat_list_build(coll, pool, items, count, &id) != 0) {
        int j;
        for (j = 0; j < count; j++) {
            flat_value_release(coll, pool, &items[j]);
        }
        free(items);
        return -1;
    }
    {
        int j;
        for (j = 0; j < count; j++) {
            flat_value_release(coll, pool, &items[j]);
        }
    }
    free(items);
    return flat_value_set_list(out, id);
}

static int parse_object_key(const char **p, char *key, size_t key_max) {
    char buf[FLAT_OBJ_KEY_MAX + 1];
    size_t len = 0;
    char q;

    *p = skip_ws(*p);
    if (**p == '\'' || **p == '"') {
        q = **p;
        if (parse_quoted_payload(*p, buf, sizeof buf, &len) != 0) {
            return -1;
        }
        (*p)++;
        while (**p && **p != q) {
            (*p)++;
        }
        if (**p == q) {
            (*p)++;
        }
        if (len >= key_max) {
            return -1;
        }
        memcpy(key, buf, len);
        key[len] = '\0';
        return 0;
    }
    return parse_ident(p, key, key_max);
}

static int parse_object_literal(const char **p, FlatValue *out, FlatStringPool *pool,
                                FlatCollectionPool *coll, FlatValue *vars, int var_count,
                                const char (*var_names)[64]) {
    char (*keys)[FLAT_OBJ_KEY_MAX + 1] = NULL;
    FlatValue *vals = NULL;
    int count = 0;
    int cap = 0;
    int i;
    uint32_t id;
    int rc = -1;

    *p = skip_ws(*p);
    if (**p != '{') return -1;
    (*p)++;
    for (;;) {
        *p = skip_ws(*p);
        if (**p == '}') {
            (*p)++;
            break;
        }
        if (count == cap) {
            int ncap = cap ? cap * 2 : 8;
            char (*new_keys)[FLAT_OBJ_KEY_MAX + 1];
            FlatValue *new_vals;
            if (ncap < cap || (size_t)ncap > SIZE_MAX / sizeof *keys ||
                (size_t)ncap > SIZE_MAX / sizeof *vals) goto done;
            new_keys = realloc(keys, (size_t)ncap * sizeof *keys);
            if (!new_keys) goto done;
            keys = new_keys;
            new_vals = realloc(vals, (size_t)ncap * sizeof *vals);
            if (!new_vals) goto done;
            vals = new_vals;
            cap = ncap;
        }
        if (parse_object_key(p, keys[count], sizeof keys[count]) != 0) goto done;
        *p = skip_ws(*p);
        if (**p != ':') goto done;
        (*p)++;
        if (flat_value_parse_at(p, &vals[count], pool, coll, vars, var_count, var_names) != 0)
            goto done;
        /* Keep siblings alive while later fields are parsed and the object is built. */
        flat_value_retain(coll, pool, &vals[count]);
        count++;
        *p = skip_ws(*p);
        if (**p == ',') {
            (*p)++;
            continue;
        }
        if (**p == '}') {
            (*p)++;
            break;
        }
        goto done;
    }
    /* flat_obj_build() requires valid arrays even for an empty object. */
    if (!keys) {
        keys = malloc(sizeof *keys);
        if (!keys) goto done;
    }
    if (!vals) {
        vals = malloc(sizeof *vals);
        if (!vals) goto done;
    }
    if (!coll || flat_obj_build(coll, pool, keys, vals, count, &id) != 0) goto done;
    rc = flat_value_set_object(out, id);
done:
    for (i = 0; i < count; i++) flat_value_release(coll, pool, &vals[i]);
    free(keys);
    free(vals);
    return rc;
}

static int parse_quoted_string_at(const char **p, FlatValue *out, FlatStringPool *pool) {
    const char *start;
    const char *scan;
    char *buf;
    size_t cap, len = 0;
    char q;
    int rc;

    if (!p || !*p || !out || (**p != '\'' && **p != '"')) {
        return -1;
    }
    start = *p;
    q = *start;
    cap = strlen(start) + 1;
    buf = (char *)malloc(cap);
    if (!buf) {
        return -1;
    }
    if (parse_quoted_payload(start, buf, cap, &len) != 0) {
        free(buf);
        return -1;
    }
    scan = start + 1;
    while (*scan && *scan != q) {
        if (*scan == '\\' && scan[1]) {
            unsigned char escaped = (unsigned char)scan[1];
            if (escaped == (unsigned char)q || escaped == '\\' || escaped == 'n' ||
                escaped == 'r' || escaped == 't') {
                scan += 2;
                continue;
            }
        }
        scan++;
    }
    if (*scan != q) {
        free(buf);
        return -1;
    }
    *p = scan + 1;
    if (len > (size_t)flat_pool_limit_inline_bytes(pool)) {
        uint32_t id;
        rc = pool && flat_pool_alloc_copy(pool, buf, len, &id) == 0
                 ? flat_value_set_str_ref(out, id)
                 : -1;
    } else {
        rc = flat_value_set_str_inline(out, buf, len);
    }
    free(buf);
    return rc;
}

static int parse_number_at(const char **p, FlatValue *out) {
    char tmp[128];
    char panic[48];
    FlatSlotTypeKind sk;
    int hs = 0;
    size_t i = 0;
    const char *s = *p;

    {
        int seen_colon = 0;
        while (*s && i + 1 < sizeof tmp) {
            if (!seen_colon) {
                if (isdigit((unsigned char)*s) || *s == '.' || *s == '-' || *s == '+' || *s == 'e' ||
                    *s == 'E') {
                    tmp[i++] = *s++;
                } else if (*s == ':') {
                    seen_colon = 1;
                    tmp[i++] = *s++;
                } else {
                    break;
                }
            } else if (isalnum((unsigned char)*s)) {
                tmp[i++] = *s++;
            } else {
                break;
            }
        }
    }
    tmp[i] = '\0';
    if (i == 0) {
        return -1;
    }
    panic[0] = '\0';
    if (flat_number_parse_literal_with_optional_suffix(tmp, out, &sk, &hs, panic, sizeof panic) != 0) {
        return -1;
    }
    *p = s;
    return 0;
}

static int parse_paren_call(const char *rhs, FlatValue *out, FlatStringPool *pool,
                            FlatCollectionPool *coll, FlatValue *vars, int var_count,
                            const char (*var_names)[64]) {
    char inner[2048];
    char name[64];
    const char *p = rhs;
    char *close;
    char *tok;
    int vi;
    uint32_t new_id;
    FlatValue item;

    if (parse_ident(&p, name, sizeof name) != 0) {
        return -1;
    }
    p = skip_ws(p);
    if (*p != '(') {
        return -1;
    }
    snprintf(inner, sizeof inner, "%s", p + 1);
    close = strrchr(inner, ')');
    if (!close) {
        return -1;
    }
    *close = '\0';

    if (strcmp(name, "__list__") == 0 && inner[0] == '\0') {
        if (!coll || flat_list_empty(coll, pool, &new_id) != 0) {
            return -1;
        }
        return flat_value_set_list(out, new_id);
    }
    if (strcmp(name, "__list_push__") == 0) {
        char *ip = inner;
        tok = flat_str_next(&ip, ',');
        if (!tok) {
            return -1;
        }
        vi = find_var_index(trim(tok), var_count, var_names);
        if (vi < 0 || vars[vi].tag != VAL_LIST) {
            return -1;
        }
        if (!ip || *ip == '\0') {
            return -1;
        }
        p = skip_ws(ip);
        if (flat_value_parse_at(&p, &item, pool, coll, vars, var_count, var_names) != 0) {
            return -1;
        }
        if (flat_list_push_copy(coll, pool, vars[vi].u.coll_id, &item, &new_id) != 0) {
            return -1;
        }
        return flat_value_set_list(out, new_id);
    }
    if (strcmp(name, "__list_len__") == 0) {
        int len = 0;
        tok = trim(inner);
        vi = find_var_index(tok, var_count, var_names);
        if (vi < 0 || vars[vi].tag != VAL_LIST || !coll) {
            return -1;
        }
        if (flat_list_len(coll, vars[vi].u.coll_id, &len) != 0) {
            return -1;
        }
        return flat_value_set_number(out, (double)len);
    }
    if (strcmp(name, "__list_get__") == 0) {
        int ix;
        char *ip = inner;
        tok = flat_str_next(&ip, ',');
        if (!tok) {
            return -1;
        }
        vi = find_var_index(trim(tok), var_count, var_names);
        if (vi < 0 || vars[vi].tag != VAL_LIST || !coll) {
            return -1;
        }
        if (!ip || *ip == '\0') {
            return -1;
        }
        ix = (int)strtol(trim(ip), NULL, 10);
        return flat_list_get(coll, vars[vi].u.coll_id, ix, out);
    }
    return -1;
}

static int flat_value_parse_at(const char **p, FlatValue *out, FlatStringPool *pool,
                               FlatCollectionPool *coll, FlatValue *vars, int var_count,
                               const char (*var_names)[64]) {
    char ident[64];
    const char *s;
    int vi;

    if (!p || !*p || !out) {
        return -1;
    }
    s = skip_ws(*p);
    *p = s;
    if (*s == '[') {
        return parse_list_literal(p, out, pool, coll, vars, var_count, var_names);
    }
    if (*s == '{') {
        return parse_object_literal(p, out, pool, coll, vars, var_count, var_names);
    }
    if (*s == '^') {
        unsigned char *bytes = NULL;
        size_t blen = 0;
        char why[64];
        if (flat_lit_parse_blob_at(p, &bytes, &blen, why, sizeof why) != 0) {
            free(bytes);
            return -1;
        }
        if (blen == 0) {
            free(bytes);
            return flat_value_set_str_inline(out, "", 0);
        }
        if (blen <= (size_t)flat_pool_limit_inline_bytes(pool)) {
            int ok = flat_value_set_str_inline(out, (const char *)bytes, blen);
            free(bytes);
            return ok;
        }
        {
            uint32_t id;
            if (!pool || flat_pool_alloc_copy(pool, bytes, blen, &id) != 0) {
                free(bytes);
                return -1;
            }
            free(bytes);
            return flat_value_set_str_ref(out, id);
        }
    }
    if (*s == '\'' || *s == '"') {
        return parse_quoted_string_at(p, out, pool);
    }
    if (strncmp(s, "true", 4) == 0 &&
        (s[4] == '\0' || !(isalnum((unsigned char)s[4]) || s[4] == '_'))) {
        *p = s + 4;
        return flat_value_set_bool(out, 1);
    }
    if (strncmp(s, "false", 5) == 0 &&
        (s[5] == '\0' || !(isalnum((unsigned char)s[5]) || s[5] == '_'))) {
        *p = s + 5;
        return flat_value_set_bool(out, 0);
    }
    if (strncmp(s, "null", 4) == 0 &&
        (s[4] == '\0' || !(isalnum((unsigned char)s[4]) || s[4] == '_'))) {
        *p = s + 4;
        return flat_value_set_null(out);
    }
    if (isdigit((unsigned char)*s) || *s == '-' || *s == '+') {
        return parse_number_at(p, out);
    }
    if (parse_ident(&s, ident, sizeof ident) == 0) {
        vi = find_var_index(ident, var_count, var_names);
        if (vi >= 0) {
            FlatPathErr perr = FLAT_PATH_OK;
            *p = s;
            *out = vars[vi];
            if (flat_path_read_suffixes(p, out, pool, coll, vars, var_count, var_names, &perr) !=
                0) {
                return -1;
            }
            return 0;
        }
        if (*s == '(') {
            char line[4096];
            const char *end = strchr(s, ')');
            size_t n;
            if (!end) {
                return -1;
            }
            n = (size_t)(end - *p + 1);
            if (n >= sizeof line) {
                return -1;
            }
            memcpy(line, *p, n);
            line[n] = '\0';
            if (parse_paren_call(line, out, pool, coll, vars, var_count, var_names) == 0) {
                *p = end + 1;
                return 0;
            }
        }
    }
    return -1;
}

static int str_dot_value_bytes(const FlatValue *v, FlatStringPool *pool, const uint8_t **bp,
                               size_t *len) {
    if (!v || !bp || !len) {
        return -1;
    }
    if (v->tag == VAL_STR_INLINE) {
        *bp = (const uint8_t *)v->u.ins.bytes;
        *len = v->u.ins.len;
        return 0;
    }
    if (v->tag == VAL_STR_REF) {
        *bp = flat_pool_read(pool, v->u.ref_id, len);
        return *bp ? 0 : -1;
    }
    return -1;
}

static int flat_rhs_has_spaced_str_dot(const char *rhs) {
    int depth = 0;
    int quote = 0;
    int in_blob = 0;
    size_t i;

    if (!rhs) {
        return 0;
    }
    for (i = 0; rhs[i]; i++) {
        char c = rhs[i];
        if (quote) {
            if (c == '\\' && rhs[i + 1]) {
                i++;
                continue;
            }
            if (c == quote) {
                quote = 0;
            }
            continue;
        }
        if (in_blob) {
            if (c == '^') {
                in_blob = 0;
            }
            continue;
        }
        if (c == '^') {
            in_blob = 1;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = (int)c;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') {
            depth++;
            continue;
        }
        if (c == ')' || c == ']' || c == '}') {
            if (depth > 0) {
                depth--;
            }
            continue;
        }
        if (c == '.' && depth == 0 && i > 0 && isspace((unsigned char)rhs[i - 1]) &&
            isspace((unsigned char)rhs[i + 1])) {
            return 1;
        }
    }
    return 0;
}

static int flat_rhs_split_spaced_str_dot(char *rhs, char *parts[], int max_parts, int *out_count) {
    char *seg;
    int depth = 0;
    int quote = 0;
    int in_blob = 0;
    int count = 0;
    size_t i;

    if (!rhs || !parts || !out_count || max_parts < 1) {
        return -1;
    }
    *out_count = 0;
    seg = rhs;
    for (i = 0; rhs[i]; i++) {
        char c = rhs[i];
        if (quote) {
            if (c == '\\' && rhs[i + 1]) {
                i++;
                continue;
            }
            if (c == quote) {
                quote = 0;
            }
            continue;
        }
        if (in_blob) {
            if (c == '^') {
                in_blob = 0;
            }
            continue;
        }
        if (c == '^') {
            in_blob = 1;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = (int)c;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') {
            depth++;
            continue;
        }
        if (c == ')' || c == ']' || c == '}') {
            if (depth > 0) {
                depth--;
            }
            continue;
        }
        if (c == '.' && depth == 0 && i > 0 && isspace((unsigned char)rhs[i - 1]) &&
            isspace((unsigned char)rhs[i + 1])) {
            size_t j;
            rhs[i] = '\0';
            if (count >= max_parts) {
                return -1;
            }
            parts[count++] = trim(seg);
            j = i + 1;
            while (rhs[j] && isspace((unsigned char)rhs[j])) {
                j++;
            }
            if (!rhs[j]) {
                return -1;
            }
            seg = rhs + j;
            i = j - 1;
        }
    }
    if (count >= max_parts) {
        return -1;
    }
    parts[count++] = trim(seg);
    if (count < 2) {
        return -1;
    }
    {
        int k;
        for (k = 0; k < count; k++) {
            if (!parts[k] || parts[k][0] == '\0') {
                return -1;
            }
        }
    }
    *out_count = count;
    return 0;
}

static int flat_value_concat_string_parts(FlatValue *out, FlatValue *parts, int count,
                                          FlatStringPool *pool, char *panic, size_t panic_sz) {
    size_t total = 0;
    size_t off;
    char *buf;
    int i;
    const uint8_t *bp;
    size_t plen;

    for (i = 0; i < count; i++) {
        if (str_dot_value_bytes(&parts[i], pool, &bp, &plen) != 0) {
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "str.concat.type");
            }
            return -1;
        }
        if (plen > (size_t)FLAT_POOL_MAX_CHUNK - total) {
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "str.concat.size");
            }
            return -1;
        }
        total += plen;
    }
    buf = malloc(total ? total : 1u);
    if (!buf) {
        if (panic && panic_sz > 0) {
            snprintf(panic, panic_sz, "str.concat.memory");
        }
        return -1;
    }
    off = 0;
    for (i = 0; i < count; i++) {
        if (str_dot_value_bytes(&parts[i], pool, &bp, &plen) != 0) {
            free(buf);
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "str.concat.type");
            }
            return -1;
        }
        if (plen) {
            memcpy(buf + off, bp, plen);
            off += plen;
        }
    }
    if (total > (size_t)flat_pool_limit_inline_bytes(pool)) {
        uint32_t id;
        if (!pool || flat_pool_alloc_copy(pool, buf, total, &id) != 0) {
            free(buf);
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "pool.full");
            }
            return -1;
        }
        free(buf);
        return flat_value_set_str_ref(out, id);
    }
    {
        int ok = flat_value_set_str_inline(out, buf, total);
        free(buf);
        return ok;
    }
}

static int flat_value_parse_str_dot_rhs(char *rhs, FlatValue *out, FlatStringPool *pool,
                                        FlatCollectionPool *coll, FlatValue *vars, int var_count,
                                        const char (*var_names)[64],
                                        const FlatSchemaCatalog *schemas,
                                        FlatSlotType *literal_type_out, int *has_literal_type_out,
                                        char *panic, size_t panic_sz) {
    char **parts = NULL;
    FlatValue *vals = NULL;
    size_t rhs_len;
    size_t max_parts;
    int count = 0;
    int i;
    int rc = -1;

    if (!rhs) {
        return -1;
    }
    rhs_len = strlen(rhs);
    max_parts = rhs_len / 3u + 1u;
    if (max_parts < 2u || max_parts > (size_t)INT_MAX ||
        max_parts > SIZE_MAX / sizeof(*parts) || max_parts > SIZE_MAX / sizeof(*vals)) {
        return -1;
    }
    parts = (char **)malloc(max_parts * sizeof(*parts));
    vals = (FlatValue *)calloc(max_parts, sizeof(*vals));
    if (!parts || !vals) {
        free(parts);
        free(vals);
        if (panic && panic_sz > 0) {
            snprintf(panic, panic_sz, "str.concat.memory");
        }
        return -1;
    }
    if (flat_rhs_split_spaced_str_dot(rhs, parts, (int)max_parts, &count) != 0 || count < 2) {
        goto done;
    }
    for (i = 0; i < count; i++) {
        if (flat_value_parse_assign_rhs_typed(parts[i], &vals[i], pool, coll, vars, var_count,
                                            var_names, schemas, literal_type_out,
                                            has_literal_type_out, panic, panic_sz) != 0) {
            goto done;
        }
    }
    if (flat_value_concat_string_parts(out, vals, count, pool, panic, panic_sz) != 0) {
        goto done;
    }
    rc = 0;
done:
    free(parts);
    free(vals);
    return rc;
}

static const char *list_rhs_type_suffix(const char *rhs) {
    const char *p = skip_ws(rhs);
    int depth = 0;

    if (*p != '[') {
        return NULL;
    }
    for (; *p; p++) {
        if (*p == '[') {
            depth++;
        } else if (*p == ']') {
            depth--;
            if (depth == 0) {
                p++;
                p = skip_ws(p);
                if (*p == ':') {
                    return p;
                }
                return NULL;
            }
        }
    }
    return NULL;
}

int flat_value_parse_assign_rhs_typed(const char *rhs_in, FlatValue *out, FlatStringPool *pool,
                                      FlatCollectionPool *coll, FlatValue *vars, int var_count,
                                      const char (*var_names)[64], const FlatSchemaCatalog *schemas,
                                      FlatSlotType *literal_type_out, int *has_literal_type_out,
                                      char *panic, size_t panic_sz) {
    char rhs[4096];
    const char *p;
    const char *colon;
    char spec[256];
    FlatSlotType lit_ty;
    FlatValue staged;

    if (panic && panic_sz > 0) {
        panic[0] = '\0';
    }
    if (has_literal_type_out) {
        *has_literal_type_out = 0;
    }
    if (!rhs_in || !out) {
        return -1;
    }
    snprintf(rhs, sizeof rhs, "%s", rhs_in);
    trim(rhs);
    if (flat_rhs_has_spaced_str_dot(rhs)) {
        if (flat_value_parse_str_dot_rhs(rhs, out, pool, coll, vars, var_count, var_names, schemas,
                                         literal_type_out, has_literal_type_out, panic,
                                         panic_sz) != 0) {
            if (panic && panic_sz > 0 && panic[0] == '\0') {
                snprintf(panic, panic_sz, "str.concat.type");
            }
            return -1;
        }
        return 0;
    }
    colon = list_rhs_type_suffix(rhs);

    if (strncmp(rhs, "__ref__(", 8) == 0) {
        if (parse_ref_call(rhs, out, pool) != 0) {
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "pool.full");
            }
            return -1;
        }
        return 0;
    }
    /* Blob literal ^…^hex[:tN] — parse before list `:suffix` logic; set panic why. */
    if (rhs[0] == '^') {
        unsigned char *bytes = NULL;
        size_t blen = 0;
        char why[64];
        const char *bp = rhs;
        if (flat_lit_parse_blob_at(&bp, &bytes, &blen, why, sizeof why) != 0) {
            snprintf(panic, panic_sz, "%s", why[0] ? why : "lit.hex");
            free(bytes);
            return -1;
        }
        bp = skip_ws(bp);
        if (*bp != '\0') {
            snprintf(panic, panic_sz, "lit.hex.trailing");
            free(bytes);
            return -1;
        }
        if (blen == 0) {
            free(bytes);
            return flat_value_set_str_inline(out, "", 0);
        }
        if (blen <= (size_t)flat_pool_limit_inline_bytes(pool)) {
            int ok = flat_value_set_str_inline(out, (const char *)bytes, blen);
            free(bytes);
            return ok;
        }
        {
            uint32_t id;
            if (!pool || flat_pool_alloc_copy(pool, bytes, blen, &id) != 0) {
                free(bytes);
                snprintf(panic, panic_sz, "pool.full");
                return -1;
            }
            free(bytes);
            return flat_value_set_str_ref(out, id);
        }
    }
    if (strchr(rhs, '(') &&
        (strncmp(rhs, "__list__", 8) == 0 || strncmp(rhs, "__list_push__", 13) == 0 ||
         strncmp(rhs, "__list_len__", 12) == 0 || strncmp(rhs, "__list_get__", 12) == 0)) {
        if (parse_paren_call(rhs, out, pool, coll, vars, var_count, var_names) == 0) {
            return 0;
        }
    }
    p = rhs;
    if (colon) {
        size_t n = (size_t)(colon - rhs);
        if (n >= sizeof rhs) {
            return -1;
        }
        rhs[n] = '\0';
        trim(rhs);
        p = rhs;
    }
    if (flat_value_parse_at(&p, out, pool, coll, vars, var_count, var_names) != 0) {
        if (panic && panic_sz > 0 && panic[0] == '\0') {
            if (pool && flat_pool_live_slot_count(pool) >= flat_pool_limit_slots(pool)) {
                snprintf(panic, panic_sz, "pool.full");
            } else if (pool &&
                       flat_pool_bytes_used(pool) >= (size_t)flat_pool_limit_total_bytes(pool)) {
                snprintf(panic, panic_sz, "pool.full");
            } else if (coll && flat_coll_live_list_count(coll) >= flat_coll_limit_list_live(coll)) {
                snprintf(panic, panic_sz, "list.full");
            } else if (coll && flat_coll_live_object_count(coll) >= flat_coll_limit_obj_live(coll)) {
                snprintf(panic, panic_sz, "object.full");
            } else {
                snprintf(panic, panic_sz, "assign.parse");
            }
        }
        return -1;
    }
    p = skip_ws(p);
    if (*p != '\0') {
        return -1;
    }
    if (!colon || out->tag != VAL_LIST) {
        return 0;
    }
    snprintf(spec, sizeof spec, "%s", colon + 1);
    trim(spec);
    if (flat_slot_type_parse_spec(spec, &lit_ty, schemas, panic, panic_sz) != 0) {
        return -1;
    }
    if (lit_ty.list_rank > 0) {
        int skip_depth = (lit_ty.kind == FLAT_SLOT_TYPE_L && lit_ty.list_rank == 1 &&
                          lit_ty.list_leaf_sublist);
        if (!skip_depth) {
            int vr = flat_list_value_rank(coll, out->u.coll_id);
            if (vr >= 0 && vr != (int)lit_ty.list_rank) {
                snprintf(panic, panic_sz, "type.assign.list.depth");
                return -1;
            }
        }
        staged = *out;
        if (flat_list_typed_check_value(&lit_ty, out, pool, coll, schemas, &staged, panic,
                                        panic_sz) != 0) {
            return -1;
        }
        *out = staged;
    }
    if (literal_type_out) {
        *literal_type_out = lit_ty;
    }
    if (has_literal_type_out) {
        *has_literal_type_out = lit_ty.list_rank > 0 || lit_ty.kind != FLAT_SLOT_TYPE_NONE ? 1 : 0;
    }
    return 0;
}

int flat_value_parse_assign_rhs(const char *rhs_in, FlatValue *out, FlatStringPool *pool,
                                FlatCollectionPool *coll, FlatValue *vars, int var_count,
                                const char (*var_names)[64]) {
    return flat_value_parse_assign_rhs_typed(rhs_in, out, pool, coll, vars, var_count, var_names,
                                             NULL, NULL, NULL, NULL, 0);
}

static int literal_to_value(const char *lit, FlatValue *out) {
    double num;
    char buf[FLAT_INLINE_STR_MAX + 1];
    size_t len = 0;

    if (strcmp(lit, "true") == 0) {
        return flat_value_set_bool(out, 1);
    }
    if (strcmp(lit, "false") == 0) {
        return flat_value_set_bool(out, 0);
    }
    if (strcmp(lit, "null") == 0) {
        return flat_value_set_null(out);
    }
    {
        FlatSlotTypeKind sk;
        int hs = 0;
        char pbuf[48];
        if (flat_number_parse_literal_with_optional_suffix(lit, out, &sk, &hs, pbuf,
                                                           sizeof pbuf) == 0) {
            return 0;
        }
        if (pbuf[0] && strstr(lit, ":")) {
            return -1;
        }
    }
    if (try_parse_number(lit, &num) == 0) {
        return flat_value_set_number(out, num);
    }
    if (lit[0] == '\'' || lit[0] == '"') {
        if (parse_quoted_payload(lit, buf, sizeof buf, &len) != 0) {
            return -1;
        }
        return flat_value_set_str_inline(out, buf, len);
    }
    return -1;
}

static int guard_schema_lt_at(const char *line, const char *p) {
    while (p > line && isspace((unsigned char)p[-1])) {
        p--;
    }
    return p > line && p[-1] == ':';
}

static size_t guard_skip_schema_angle(const char *line, size_t i) {
    if (!line[i] || line[i] != '<' || !guard_schema_lt_at(line, &line[i])) {
        return i;
    }
    i++;
    while (line[i] && line[i] != '>') {
        i++;
    }
    if (line[i] == '>') {
        i++;
    }
    return i;
}

static const char *guard_native_call_close_paren(const char *operand) {
    const char *lp;
    const char *p;
    int depth = 0;
    int in_s = 0;
    int in_d = 0;
    int in_blob = 0;

    if (!operand) {
        return NULL;
    }
    lp = strchr(operand, '(');
    if (!lp) {
        return NULL;
    }
    for (p = lp; *p; p++) {
        if (!in_s && !in_d && *p == '^') {
            in_blob = !in_blob;
            continue;
        }
        if (in_blob) {
            continue;
        }
        if (*p == '\'' && !in_d) {
            in_s = !in_s;
            continue;
        }
        if (*p == '"' && !in_s) {
            in_d = !in_d;
            continue;
        }
        if (in_s || in_d) {
            continue;
        }
        if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
            if (depth == 0) {
                return p;
            }
        }
    }
    return NULL;
}

static int guard_eval_operand_expr(const char *expr_in, FlatValue *out, FlatStringPool *pool,
                                   FlatCollectionPool *coll, FlatValue *vars, int var_count,
                                   const char (*names)[64], FlatNativeCtx *native_ctx) {
    char expr[FGIR_MAX_LINE];
    const char *rp;
    const char *tail;
    size_t call_len;
    char call_line[FGIR_MAX_LINE];
    int vi;

    if (!expr_in || !out) {
        return -1;
    }
    snprintf(expr, sizeof expr, "%s", expr_in);
    trim(expr);
    if (flat_value_parse_assign_rhs(expr, out, pool, coll, vars, var_count, names) == 0) {
        return 0;
    }
    vi = find_var_index(expr, var_count, names);
    if (vi >= 0) {
        *out = vars[vi];
        return 0;
    }
    if (literal_to_value(expr, out) == 0) {
        return 0;
    }
    if (!native_ctx || !strchr(expr, '(')) {
        return -1;
    }
    rp = guard_native_call_close_paren(expr);
    if (!rp) {
        return -1;
    }
    call_len = (size_t)(rp - expr + 1u);
    if (call_len >= sizeof call_line) {
        return -1;
    }
    memcpy(call_line, expr, call_len);
    call_line[call_len] = '\0';
    tail = rp + 1;
    while (*tail && isspace((unsigned char)*tail)) {
        tail++;
    }
    if (!flat_native_is_call_line(call_line)) {
        return -1;
    }
    if (flat_native_eval_call(native_ctx, call_line, out) != 0) {
        return -1;
    }
    if (*tail == '\0') {
        return 0;
    }
    if (*tail != '.') {
        return -1;
    }
    {
        const char *path = tail;
        FlatPathErr perr = FLAT_PATH_OK;

        if (flat_path_read_suffixes(&path, out, pool, coll, vars, var_count, names, &perr) != 0) {
            return -1;
        }
        while (*path && isspace((unsigned char)*path)) {
            path++;
        }
        if (*path != '\0') {
            return -1;
        }
    }
    return 0;
}

int flat_value_eval_guard(const char *expr, FlatValue *vars, int var_count, const char (*names)[64],
                          FlatStringPool *pool, FlatCollectionPool *coll,
                          const uint8_t *var_has_slot_type, const FlatSlotType *var_slot_types,
                          char *panic, size_t panic_sz, void *native_ctx_in) {
    FlatNativeCtx *native_ctx = (FlatNativeCtx *)native_ctx_in;
    char *buf = NULL;
    char *oppos = NULL;
    char *lhs;
    int op = 0;
    int result = 0;
    FlatValue lv;
    FlatValue rv;
    int li = -1;
    int ri = -1;
    size_t i;
    size_t blen;
    char quote = '\0';

    if (panic && panic_sz > 0) {
        panic[0] = '\0';
    }
    if (!expr) {
        return 0;
    }

    blen = strlen(expr);
    if (blen == SIZE_MAX) {
        return 0;
    }
    buf = (char *)malloc(blen + 1);
    if (!buf) {
        if (panic && panic_sz > 0) {
            snprintf(panic, panic_sz, "memory.alloc");
        }
        return -1;
    }
    memcpy(buf, expr, blen + 1);
    lhs = trim(buf);
    blen = strlen(lhs);

    for (i = 0; i < blen; i++) {
        char c = lhs[i];

        if (quote) {
            if (c == '\\' && i + 1 < blen) {
                i++;
                continue;
            }
            if (c == quote) {
                quote = '\0';
            }
            continue;
        }
        if (c == '^') {
            /* Skip ^payload^ blob literal (may contain '=' padding for b32). */
            i++;
            while (i < blen && lhs[i] != '^') {
                i++;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            continue;
        }

        {
            size_t after = guard_skip_schema_angle(lhs, i);
            if (after > i) {
                i = after - 1;
                continue;
            }
        }

        if (i + 1 < blen && c == '!' && lhs[i + 1] == '=') {
            oppos = &lhs[i];
            op = 5;
            break;
        }
        if (i + 1 < blen && c == '=' && lhs[i + 1] == '=') {
            oppos = &lhs[i];
            op = 0;
            break;
        }
        if (i + 1 < blen && c == '>' && lhs[i + 1] == '=') {
            oppos = &lhs[i];
            op = 1;
            break;
        }
        if (i + 1 < blen && c == '<' && lhs[i + 1] == '=') {
            oppos = &lhs[i];
            op = 2;
            break;
        }
        if (c == '>' && (i + 1 >= blen || lhs[i + 1] != '=')) {
            oppos = &lhs[i];
            op = 3;
            break;
        }
        if (c == '<' && (i + 1 >= blen || lhs[i + 1] != '=')) {
            oppos = &lhs[i];
            op = 4;
            break;
        }
    }

    if (!oppos) {
        goto done;
    }

    *oppos = '\0';
    {
        char *left_expr = trim(lhs);
        char *right_expr = trim(oppos + (op == 5 || op <= 2 ? 2 : 1));

        li = find_var_index(left_expr, var_count, names);
        ri = find_var_index(right_expr, var_count, names);

        if (guard_eval_operand_expr(left_expr, &lv, pool, coll, vars, var_count, names,
                                    native_ctx) != 0) {
            goto done;
        }
        if (guard_eval_operand_expr(right_expr, &rv, pool, coll, vars, var_count, names,
                                    native_ctx) != 0) {
            goto done;
        }
    }

    if (lv.tag == VAL_NUMBER && rv.tag == VAL_NUMBER) {
        int cr;
        int rel_op = op == 5 ? 0 : op;
        if (var_has_slot_type && var_slot_types && li >= 0 && ri >= 0 &&
            var_has_slot_type[li] && var_has_slot_type[ri] &&
            flat_slot_type_is_scalar(&var_slot_types[li]) &&
            flat_slot_type_is_scalar(&var_slot_types[ri]) &&
            !flat_slot_type_equals(&var_slot_types[li], &var_slot_types[ri]) &&
            (var_slot_types[li].kind == FLAT_SLOT_TYPE_B ||
             var_slot_types[ri].kind == FLAT_SLOT_TYPE_B)) {
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "type.compare.incompatible");
            }
            result = -1;
            goto done;
        }
        cr = flat_number_compare_rel(&lv, &rv, rel_op, panic, panic_sz);
        if (cr == -2) {
            result = -1;
            goto done;
        }
        result = cr ? 1 : 0;
        if (op == 5) {
            result = result ? 0 : 1;
        }
        goto done;
    }

    if (op == 0 || op == 5) {
        if (var_has_slot_type && var_slot_types && li >= 0 && ri >= 0 &&
            var_has_slot_type[li] && var_has_slot_type[ri] &&
            flat_slot_type_is_scalar(&var_slot_types[li]) &&
            flat_slot_type_is_scalar(&var_slot_types[ri]) &&
            !flat_slot_type_equals(&var_slot_types[li], &var_slot_types[ri])) {
            if (panic && panic_sz > 0) {
                snprintf(panic, panic_sz, "type.compare.incompatible");
            }
            result = -1;
            goto done;
        }
        if ((lv.tag == VAL_LIST || lv.tag == VAL_OBJECT) &&
            (rv.tag == VAL_LIST || rv.tag == VAL_OBJECT)) {
            result = flat_json_values_structural_equal(&lv, &rv, pool, coll) ? 1 : 0;
        } else {
            result = flat_value_equals(&lv, &rv, pool);
        }
        if (op == 5) {
            result = result ? 0 : 1;
        }
    }

done:
    free(buf);
    return result;
}
