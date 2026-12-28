#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_obj_path.h"
#include "flat_value.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int split_two_args(char *inner, char **left, char **right) {
    int depth = 0;
    char quote = 0;
    char *p;
    for (p = inner; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')')) {
            if (depth > 0) {
                depth--;
            }
        } else if (!quote && depth == 0 && *p == ',') {
            *p = '\0';
            *left = flat_native_trim(inner);
            *right = flat_native_trim(p + 1);
            return 0;
        }
    }
    return -1;
}

static int split_three_args(char *inner, char **first, char **second, char **third) {
    int depth = 0;
    char quote = 0;
    char *p;
    char *c1 = NULL;
    char *c2 = NULL;
    for (p = inner; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')')) {
            if (depth > 0) {
                depth--;
            }
        } else if (!quote && depth == 0 && *p == ',') {
            if (!c1) {
                *p = '\0';
                c1 = p;
            } else if (!c2) {
                *p = '\0';
                c2 = p;
                break;
            }
        }
    }
    if (!c1 || !c2) {
        return -1;
    }
    *first = flat_native_trim(inner);
    *second = flat_native_trim(c1 + 1);
    *third = flat_native_trim(c2 + 1);
    return 0;
}

static int parse_obj_arg(FlatNativeCtx *ctx, const char *expr, FlatValue *out) {
    if (flat_native_parse_rhs(ctx, expr, out) != 0 || out->tag != VAL_OBJECT) {
        return -1;
    }
    return 0;
}

static int parse_list_arg(FlatNativeCtx *ctx, const char *expr, FlatValue *out) {
    if (flat_native_parse_rhs(ctx, expr, out) != 0 || out->tag != VAL_LIST) {
        return -1;
    }
    return 0;
}

static int key_string_from_value(FlatNativeCtx *ctx, const FlatValue *v, char *key,
                                 size_t key_sz) {
    size_t len;

    if (!v || !key || key_sz == 0) {
        return -1;
    }
    if (v->tag != VAL_STR_INLINE && v->tag != VAL_STR_REF) {
        return -1;
    }
    if (flat_value_get_cstr(v, ctx->pool, key, key_sz) != 0) {
        return -1;
    }
    len = strlen(key);
    if (len == 0 || len > FLAT_OBJ_KEY_MAX) {
        return -1;
    }
    return 0;
}

static int is_simple_ident(const char *s) {
    size_t i;
    if (!s || !s[0]) {
        return 0;
    }
    if (!(isalpha((unsigned char)s[0]) || s[0] == '_')) {
        return 0;
    }
    for (i = 1; s[i]; i++) {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_')) {
            return 0;
        }
    }
    return 1;
}

static char *path_join_for_set2(const char *root, const FlatObjPathSegs *path) {
    size_t root_len;
    size_t total;
    size_t pos;
    int i;
    char *out;

    if (!root || !path || path->n <= 0) return NULL;
    root_len = strlen(root);
    total = root_len;
    for (i = 0; i < path->n; i++) {
        size_t key_len = strlen(path->keys[i]);
        if (total > SIZE_MAX - 2 || key_len > SIZE_MAX - total - 2) return NULL;
        total += 1 + key_len;
    }
    if (total == SIZE_MAX) return NULL;
    out = (char *)malloc(total + 1);
    if (!out) return NULL;
    memcpy(out, root, root_len);
    pos = root_len;
    for (i = 0; i < path->n; i++) {
        size_t key_len = strlen(path->keys[i]);
        out[pos++] = '.';
        memcpy(out + pos, path->keys[i], key_len);
        pos += key_len;
    }
    out[pos] = '\0';
    return out;
}

static int parse_path_arg(FlatNativeCtx *ctx, const char *expr, FlatObjPathSegs *path,
                          const char *fn) {
    FlatValue pv;
    FlatPathErr err = FLAT_PATH_OK;

    if (!ctx || !expr || !path) {
        return -1;
    }
    if (flat_native_parse_expr(ctx, expr, &pv) != 0) {
        flat_path_reason(FLAT_PATH_SYNTAX, fn, ctx->panic_detail, sizeof ctx->panic_detail);
        return -1;
    }
    if (pv.tag != VAL_STR_INLINE && pv.tag != VAL_STR_REF) {
        flat_path_reason(FLAT_PATH_ARG_TYPE, fn, ctx->panic_detail, sizeof ctx->panic_detail);
        return -1;
    }
    if (flat_obj_path_from_value(&pv, ctx->pool, path) != 0) {
        flat_path_reason(FLAT_PATH_SYNTAX, fn, ctx->panic_detail, sizeof ctx->panic_detail);
        return -1;
    }
    (void)err;
    return 0;
}

static int obj_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    if (ctx && why) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    }
    return -1;
}

static int io_err(FlatNativeCtx *ctx) {
    if (ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    return -1;
}

static int io_ok(FlatNativeCtx *ctx) {
    if (ctx->io_status) {
        *ctx->io_status = FLAT_IO_OK;
    }
    return 0;
}

int flat_native_obj_empty(FlatNativeCtx *ctx) {
    uint32_t id;
    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.empty");
    }
    if (ctx->inner && ctx->inner[0] != '\0') {
        return obj_fail(ctx, "obj.empty.args");
    }
    io_ok(ctx);
    if (flat_obj_empty(ctx->coll, ctx->pool, &id) != 0) {
        return obj_fail(ctx, "obj.full");
    }
    return flat_value_set_object(ctx->out, id);
}

int flat_native_obj_get(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *obj_e;
    char *key_e;
    FlatValue obj_v;
    FlatObjPathSegs path;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.get");
    }
    memset(&obj_v, 0, sizeof obj_v);
    ctx->panic_detail[0] = '\0';
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.get.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_two_args(inner_buf, &obj_e, &key_e) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.get.args");
    }
    io_ok(ctx);
    if (parse_obj_arg(ctx, obj_e, &obj_v) != 0) {
        obj_fail(ctx, "obj.get.type");
        goto out;
    }
    if (parse_path_arg(ctx, key_e, &path, "get") != 0) {
        io_err(ctx);
        goto out;
    }
    if (flat_obj_get_path(ctx->coll, obj_v.u.coll_id, &path, ctx->out) != 0) {
        flat_path_reason(FLAT_PATH_MISSING, "get", ctx->panic_detail, sizeof ctx->panic_detail);
        io_err(ctx);
        goto out;
    }
    rc = 0;
out:
    flat_native_parse_rhs_release(ctx, &obj_v);
    free(inner_buf);
    return rc;
}

int flat_native_obj_set(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *obj_e;
    char *key_e;
    char *val_e;
    FlatValue obj_v;
    FlatValue val;
    FlatObjPathSegs path;
    uint32_t new_id;
    int rc;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.set");
    }
    ctx->panic_detail[0] = '\0';
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.set.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_three_args(inner_buf, &obj_e, &key_e, &val_e) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.set.args");
    }
    io_ok(ctx);
    memset(&obj_v, 0, sizeof obj_v);
    if (parse_obj_arg(ctx, obj_e, &obj_v) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return obj_fail(ctx, "obj.set.type");
    }
    if (parse_path_arg(ctx, key_e, &path, "set") != 0 ||
        flat_native_parse_expr(ctx, val_e, &val) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        if (ctx->panic_detail[0] == '\0') {
            free(inner_buf);
            return obj_fail(ctx, "obj.set.args");
        }
        free(inner_buf);
        return io_err(ctx);
    }
    if (is_simple_ident(obj_e) && ctx->var_names && ctx->var_slot_types && ctx->var_has_slot_type) {
        char *full;
        FlatValue new_root;
        FlatPathErr perr = FLAT_PATH_OK;
        FlatPathTypedCtx ptc;

        full = path_join_for_set2(obj_e, &path);
        if (full) {
            memset(&ptc, 0, sizeof ptc);
            ptc.schemas = ctx->bc ? &ctx->bc->schemas : NULL;
            ptc.var_slot_types = ctx->var_slot_types;
            ptc.var_has_slot_type = ctx->var_has_slot_type;
            ptc.type_panic = ctx->panic_detail;
            ptc.type_panic_sz = sizeof ctx->panic_detail;
            ctx->panic_detail[0] = '\0';
            if (flat_path_set2(ctx->coll, ctx->pool, ctx->vars, ctx->var_count, ctx->var_names,
                               full, &val, &new_root, &perr, &ptc) == 0) {
                *ctx->out = new_root;
                flat_value_retain(ctx->coll, ctx->pool, ctx->out);
                free(full);
                flat_native_parse_rhs_release(ctx, &obj_v);
                free(inner_buf);
                return 0;
            }
            free(full);
            if (ctx->panic_detail[0] != '\0') {
                flat_native_parse_rhs_release(ctx, &obj_v);
                free(inner_buf);
                return io_err(ctx);
            }
        }
    }
    rc = flat_obj_set_path_copy(ctx->coll, ctx->pool, obj_v.u.coll_id, &path, &val, &new_id);
    flat_native_parse_rhs_release(ctx, &obj_v);
    if (rc == -2) {
        flat_path_reason(FLAT_PATH_SET, "set", ctx->panic_detail, sizeof ctx->panic_detail);
        free(inner_buf);
        return io_err(ctx);
    }
    if (rc != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.full");
    }
    free(inner_buf);
    return flat_value_set_object(ctx->out, new_id);
}

int flat_native_obj_has(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *obj_e;
    char *key_e;
    FlatValue obj_v;
    FlatObjPathSegs path;
    int has = 0;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.has");
    }
    ctx->panic_detail[0] = '\0';
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.has.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_two_args(inner_buf, &obj_e, &key_e) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.has.args");
    }
    io_ok(ctx);
    memset(&obj_v, 0, sizeof obj_v);
    if (parse_obj_arg(ctx, obj_e, &obj_v) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return obj_fail(ctx, "obj.has.type");
    }
    if (parse_path_arg(ctx, key_e, &path, "has") != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return io_err(ctx);
    }
    if (flat_obj_has_path(ctx->coll, obj_v.u.coll_id, &path, &has) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return obj_fail(ctx, "obj.has");
    }
    flat_native_parse_rhs_release(ctx, &obj_v);
    free(inner_buf);
    return flat_value_set_bool(ctx->out, has ? 1 : 0);
}

int flat_native_obj_len(FlatNativeCtx *ctx) {
    FlatValue obj_v;
    int len;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.len");
    }
    io_ok(ctx);
    if (parse_obj_arg(ctx, ctx->inner, &obj_v) != 0) {
        return obj_fail(ctx, "obj.len.type");
    }
    if (flat_obj_len(ctx->coll, obj_v.u.coll_id, &len) != 0) {
        return obj_fail(ctx, "obj.len");
    }
    return flat_value_set_number(ctx->out, (double)len);
}

int flat_native_obj_remove(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *obj_e;
    char *key_e;
    FlatValue obj_v;
    FlatObjPathSegs path;
    uint32_t new_id;
    int rc;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.remove");
    }
    ctx->panic_detail[0] = '\0';
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.remove.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_two_args(inner_buf, &obj_e, &key_e) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.remove.args");
    }
    io_ok(ctx);
    memset(&obj_v, 0, sizeof obj_v);
    if (parse_obj_arg(ctx, obj_e, &obj_v) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return obj_fail(ctx, "obj.remove.type");
    }
    if (parse_path_arg(ctx, key_e, &path, "remove") != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        free(inner_buf);
        return io_err(ctx);
    }
    rc = flat_obj_remove_path_copy(ctx->coll, ctx->pool, obj_v.u.coll_id, &path, &new_id);
    flat_native_parse_rhs_release(ctx, &obj_v);
    if (rc == -2) {
        flat_path_reason(FLAT_PATH_TYPE, "remove", ctx->panic_detail, sizeof ctx->panic_detail);
        free(inner_buf);
        return io_err(ctx);
    }
    if (rc != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.full");
    }
    free(inner_buf);
    return flat_value_set_object(ctx->out, new_id);
}

int flat_native_obj_set2(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *path_e;
    char *val_e;
    FlatValue val;
    FlatValue new_root;
    FlatPathErr err = FLAT_PATH_OK;
    int i;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.set2");
    }
    ctx->panic_detail[0] = '\0';
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.set2.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_two_args(inner_buf, &path_e, &val_e) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.set2.args");
    }
    io_ok(ctx);
    if (flat_native_parse_expr(ctx, val_e, &val) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.set2.args");
    }
    {
        const char *rp = path_e;
        size_t rn = 0;

        while (*rp && isspace((unsigned char)*rp)) {
            rp++;
        }
        while (rp[rn] && (isalnum((unsigned char)rp[rn]) || rp[rn] == '_')) {
            rn++;
        }
        if (rn > 0) {
            for (i = 0; i < ctx->var_count; i++) {
                if (ctx->var_names && strlen(ctx->var_names[i]) == rn &&
                    memcmp(ctx->var_names[i], rp, rn) == 0) {
                    if (ctx->vars[i].tag != VAL_OBJECT) {
                        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s",
                                 "obj.set2.root");
                        free(inner_buf);
                        return io_err(ctx);
                    }
                    break;
                }
            }
        }
    }
    {
        FlatPathTypedCtx ptc;

        memset(&ptc, 0, sizeof ptc);
        ptc.type_panic = ctx->panic_detail;
        ptc.type_panic_sz = sizeof ctx->panic_detail;
        if (ctx->bc) {
            ptc.schemas = &ctx->bc->schemas;
        }
        ptc.var_slot_types = ctx->var_slot_types;
        ptc.var_has_slot_type = ctx->var_has_slot_type;
        if (flat_path_set2(ctx->coll, ctx->pool, ctx->vars, ctx->var_count, ctx->var_names, path_e,
                           &val, &new_root, &err, &ptc) != 0) {
            if (ctx->panic_detail[0] == '\0') {
                flat_path_reason(err, "set2", ctx->panic_detail, sizeof ctx->panic_detail);
            }
            free(inner_buf);
            return io_err(ctx);
        }
    }
    *ctx->out = new_root;
    flat_value_retain(ctx->coll, ctx->pool, ctx->out);
    free(inner_buf);
    return 0;
}

static int build_key_value_lists(FlatNativeCtx *ctx, uint32_t obj_id, int keys_not_values,
                                 uint32_t *out_list_id) {
    FlatValue *items = NULL;
    int len;
    int i;
    int rc = -1;
    const char *k;
    FlatValue v;

    if (flat_obj_len(ctx->coll, obj_id, &len) != 0) {
        return -1;
    }
    if (len == 0) {
        return flat_list_empty(ctx->coll, ctx->pool, out_list_id);
    }
    if ((size_t)len > SIZE_MAX / sizeof(*items)) {
        return -1;
    }
    items = (FlatValue *)malloc((size_t)len * sizeof(*items));
    if (!items) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        if (flat_obj_entry_at(ctx->coll, obj_id, i, &k, &v) != 0 || !k) {
            goto out;
        }
        if (keys_not_values) {
            size_t klen = strlen(k);
            if (flat_value_set_str_inline(&items[i], k, klen) != 0) {
                goto out;
            }
        } else {
            items[i] = v;
        }
    }
    rc = flat_list_build(ctx->coll, ctx->pool, items, len, out_list_id);
out:
    free(items);
    return rc;
}

int flat_native_obj_keys(FlatNativeCtx *ctx) {
    FlatValue obj_v;
    uint32_t list_id;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.keys");
    }
    io_ok(ctx);
    memset(&obj_v, 0, sizeof obj_v);
    if (parse_obj_arg(ctx, ctx->inner, &obj_v) != 0) {
        return obj_fail(ctx, "obj.keys.type");
    }
    if (build_key_value_lists(ctx, obj_v.u.coll_id, 1, &list_id) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        return obj_fail(ctx, "obj.keys");
    }
    flat_native_parse_rhs_release(ctx, &obj_v);
    return flat_value_set_list(ctx->out, list_id);
}

int flat_native_obj_values(FlatNativeCtx *ctx) {
    FlatValue obj_v;
    uint32_t list_id;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.values");
    }
    io_ok(ctx);
    memset(&obj_v, 0, sizeof obj_v);
    if (parse_obj_arg(ctx, ctx->inner, &obj_v) != 0) {
        return obj_fail(ctx, "obj.values.type");
    }
    if (build_key_value_lists(ctx, obj_v.u.coll_id, 0, &list_id) != 0) {
        flat_native_parse_rhs_release(ctx, &obj_v);
        return obj_fail(ctx, "obj.values");
    }
    flat_native_parse_rhs_release(ctx, &obj_v);
    return flat_value_set_list(ctx->out, list_id);
}

int flat_native_obj_from_kvs(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *keys_s;
    char *vals_s;
    FlatValue keys_v;
    FlatValue vals_v;
    char (*keys_buf)[FLAT_OBJ_KEY_MAX + 1] = NULL;
    FlatValue *vals_arr = NULL;
    uint32_t obj_id;
    int n_keys;
    int n_vals;
    int i;
    int j;
    int rc = -1;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->coll) {
        return obj_fail(ctx, "obj.from_kvs");
    }
    ctx->panic_detail[0] = '\0';
    io_ok(ctx);
    memset(&keys_v, 0, sizeof keys_v);
    memset(&vals_v, 0, sizeof vals_v);
    if (!ctx->inner || ctx->inner[0] == '\0') {
        return obj_fail(ctx, "obj.from_kvs.args");
    }
    inner_buf = (char *)malloc(strlen(ctx->inner) + 1);
    if (!inner_buf) return obj_fail(ctx, "obj.from_kvs.memory");
    memcpy(inner_buf, ctx->inner, strlen(ctx->inner) + 1);
    if (split_two_args(inner_buf, &keys_s, &vals_s) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.from_kvs.args");
    }
    if (parse_list_arg(ctx, keys_s, &keys_v) != 0 || parse_list_arg(ctx, vals_s, &vals_v) != 0) {
        free(inner_buf);
        return obj_fail(ctx, "obj.from_kvs.type");
    }
    if (flat_list_len(ctx->coll, keys_v.u.coll_id, &n_keys) != 0 ||
        flat_list_len(ctx->coll, vals_v.u.coll_id, &n_vals) != 0) {
        goto out_release;
    }
    if (n_keys != n_vals) {
        obj_fail(ctx, "obj.from_kvs.len");
        goto out_release;
    }
    if (n_keys > flat_coll_limit_obj_fields(ctx->coll)) {
        obj_fail(ctx, "obj.full");
        goto out_release;
    }
    if (n_keys > 0) {
        if ((size_t)n_keys > SIZE_MAX / sizeof(*keys_buf) ||
            (size_t)n_keys > SIZE_MAX / sizeof(*vals_arr)) {
            obj_fail(ctx, "obj.full");
            goto out_release;
        }
        keys_buf = (char (*)[FLAT_OBJ_KEY_MAX + 1])calloc((size_t)n_keys, sizeof(*keys_buf));
        vals_arr = (FlatValue *)malloc((size_t)n_keys * sizeof(*vals_arr));
        if (!keys_buf || !vals_arr) {
            obj_fail(ctx, "obj.full");
            goto out_release;
        }
    }
    for (i = 0; i < n_keys; i++) {
        FlatValue key_v;
        if (flat_list_get(ctx->coll, keys_v.u.coll_id, i, &key_v) != 0) {
            goto out_release;
        }
        if (key_string_from_value(ctx, &key_v, keys_buf[i], sizeof keys_buf[i]) != 0) {
            obj_fail(ctx, "obj.from_kvs.key");
            goto out_release;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(keys_buf[i], keys_buf[j]) == 0) {
                obj_fail(ctx, "obj.from_kvs.duplicate");
                goto out_release;
            }
        }
        if (flat_list_get(ctx->coll, vals_v.u.coll_id, i, &vals_arr[i]) != 0) {
            goto out_release;
        }
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys_buf, vals_arr, n_keys, &obj_id) != 0) {
        obj_fail(ctx, "obj.full");
        goto out_release;
    }
    if (flat_value_set_object(ctx->out, obj_id) != 0) {
        obj_fail(ctx, "obj.from_kvs");
        goto out_release;
    }
    rc = 0;
out_release:
    free(keys_buf);
    free(vals_arr);
    flat_native_parse_rhs_release(ctx, &keys_v);
    flat_native_parse_rhs_release(ctx, &vals_v);
    free(inner_buf);
    return rc;
}
