#include "flat_list_shape.h"
#include "flat_number.h"
#include "flat_number.h"
#include "flat_native_mod.h"
#include "flat_native_tag.h"
#include "flat_native_util.h"
#include "flat_runtime_limits.h"
#include "flat_value.h"

#include <ctype.h>
#include <math.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int list_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    if (ctx && why) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    }
    return -1;
}

static int list_cow_fail(FlatNativeCtx *ctx, uint32_t list_id, const char *fn) {
    int cur_len = 0;
    char why[64];

    if (ctx && ctx->coll && flat_list_len(ctx->coll, list_id, &cur_len) == 0 &&
        cur_len >= flat_coll_limit_list_elems(ctx->coll)) {
        return list_fail(ctx, "list.elems");
    }
    if (ctx && ctx->coll &&
        flat_coll_live_list_count(ctx->coll) >= flat_coll_limit_list_live(ctx->coll)) {
        return list_fail(ctx, "list.full");
    }
    snprintf(why, sizeof why, "list.%s", fn);
    return list_fail(ctx, why);
}

static int parse_list_arg(FlatNativeCtx *ctx, const char *expr, FlatValue *list_v) {
    return flat_native_parse_rhs(ctx, expr, list_v) == 0 && list_v->tag == VAL_LIST ? 0 : -1;
}

static int32_t list_elem_limit(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->coll) {
        return 0;
    }
    return flat_coll_limit_list_elems(ctx->coll);
}

static int list_limit(FlatNativeCtx *ctx) {
    int32_t limit = list_elem_limit(ctx);
    return limit > 0 ? (int)limit : 0;
}

static const char *list_trim_const(const char *s) {
    if (!s) {
        return "";
    }
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    return s;
}

/* Count top-level comma-separated operands (read-only; does not mutate text). */
static int count_variadic_args_readonly(const char *inner) {
    int depth = 0;
    int n = 0;
    char quote = 0;
    const char *p;
    const char *start;

    if (!inner) {
        return -1;
    }
    start = list_trim_const(inner);
    if (*start == '\0') {
        return 0;
    }
    n = 1;
    for (p = start; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(' || *p == '{')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')' || *p == '}')) {
            if (depth > 0) {
                depth--;
            }
        } else if (!quote && depth == 0 && *p == ',') {
            const char *next = list_trim_const(p + 1);
            if (*next == '\0') {
                return -1;
            }
            n++;
        }
    }
    return n;
}

static int list_alloc_count(int count, size_t item_size, void **out) {
    if (!out || count < 0 || item_size == 0 ||
        (size_t)count > SIZE_MAX / item_size) {
        return -1;
    }
    *out = malloc((size_t)(count ? count : 1) * item_size);
    return *out ? 0 : -1;
}

static int list_inner_copy(const char *inner, char **buf_out) {
    size_t inner_len;

    if (!inner || !buf_out) {
        return -1;
    }
    *buf_out = NULL;
    inner_len = strlen(inner);
    if (inner_len >= (size_t)INT_MAX) {
        return -1;
    }
    if (list_alloc_count((int)inner_len + 1, sizeof(char), (void **)buf_out) != 0) {
        return -1;
    }
    memcpy(*buf_out, inner, inner_len + 1);
    return 0;
}

static int list_raw_index_from_value(const FlatValue *idx_v, int *out_raw) {
    double n;

    if (!idx_v || idx_v->tag != VAL_NUMBER || !out_raw) {
        return -1;
    }
    n = flat_number_as_f64(idx_v);
    if (!isfinite(n) || n != floor(n) ||
        n < (double)INT_MIN || n > (double)INT_MAX) {
        return -1;
    }
    *out_raw = (int)n;
    return 0;
}

static int list_resolve_elem_index(FlatNativeCtx *ctx, uint32_t list_id, const FlatValue *idx_v,
                                   int *out_ix) {
    int raw;
    int len;

    if (list_raw_index_from_value(idx_v, &raw) != 0) {
        return -1;
    }
    if (flat_list_len(ctx->coll, list_id, &len) != 0) {
        return -1;
    }
    return flat_list_index_resolve(raw, len, out_ix);
}

static int list_resolve_insert_index(FlatNativeCtx *ctx, uint32_t list_id, const FlatValue *idx_v,
                                     int *out_ix) {
    int raw;
    int len;

    if (list_raw_index_from_value(idx_v, &raw) != 0) {
        return -1;
    }
    if (flat_list_len(ctx->coll, list_id, &len) != 0) {
        return -1;
    }
    return flat_list_insert_index_resolve(raw, len, out_ix);
}

static int split_three_args(char *inner, char **first, char **second, char **third) {
    int depth = 0;
    char *p;
    char *c1 = NULL;
    char *c2 = NULL;

    for (p = inner; *p; p++) {
        if (*p == '[' || *p == '(') {
            depth++;
        } else if (*p == ']' || *p == ')') {
            if (depth > 0) {
                depth--;
            }
        } else if (*p == ',' && depth == 0) {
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

static int split_two_args(char *inner, char **left, char **right) {
    int depth = 0;
    char quote = 0;
    char *p;

    for (p = inner; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(' || *p == '{')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')' || *p == '}')) {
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

static int split_variadic_args(char *inner, char *parts[], int max_parts, int *out_count) {
    int depth = 0;
    int n = 0;
    char quote = 0;
    char *start;
    char *p;

    if (!inner || !parts || !out_count || max_parts <= 0) {
        return -1;
    }
    start = flat_native_trim(inner);
    if (*start == '\0') {
        *out_count = 0;
        return 0;
    }
    parts[n++] = start;
    for (p = start; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(' || *p == '{')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')' || *p == '}')) {
            if (depth > 0) {
                depth--;
            }
        } else if (!quote && depth == 0 && *p == ',') {
            *p = '\0';
            start = flat_native_trim(p + 1);
            if (*start == '\0') {
                return -1;
            }
            if (n >= max_parts) {
                return -1;
            }
            parts[n++] = start;
        }
    }
    *out_count = n;
    return 0;
}

int flat_native_list_empty(FlatNativeCtx *ctx) {
    uint32_t id;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.empty");
    }
    if (ctx->inner && ctx->inner[0] != '\0') {
        return list_fail(ctx, "list.empty.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (flat_list_empty(ctx->coll, ctx->pool, &id) != 0) {
        return list_fail(ctx, "list.full");
    }
    return flat_value_set_list(ctx->out, id);
}

int flat_native_list_pack(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char **parts = NULL;
    FlatValue *items = NULL;
    int count = 0;
    int max_parts;
    int i;
    uint32_t id;
    size_t inner_len;
    int rc = -1;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.pack");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (!ctx->inner) {
        return list_fail(ctx, "list.pack.args");
    }
    inner_len = strlen(ctx->inner);
    if (inner_len == 0) {
        if (flat_list_empty(ctx->coll, ctx->pool, &id) != 0) {
            return list_fail(ctx, "list.full");
        }
        return flat_value_set_list(ctx->out, id);
    }
    if (inner_len >= (size_t)INT_MAX) {
        return list_fail(ctx, "list.pack.args");
    }
    {
        int32_t elem_lim = list_elem_limit(ctx);
        int arg_count = count_variadic_args_readonly(ctx->inner);

        if (arg_count < 0) {
            return list_fail(ctx, "list.pack.args");
        }
        if (elem_lim > 0 && arg_count > elem_lim) {
            return list_fail(ctx, "list.elems");
        }
    }
    max_parts = list_limit(ctx);
    if ((size_t)max_parts > inner_len + 1) {
        max_parts = (int)(inner_len + 1);
    }
    if (max_parts <= 0 ||
        list_alloc_count((int)inner_len + 1, sizeof(char), (void **)&inner_buf) != 0 ||
        list_alloc_count(max_parts, sizeof(char *), (void **)&parts) != 0 ||
        list_alloc_count(max_parts, sizeof(FlatValue), (void **)&items) != 0) {
        free(inner_buf);
        free(parts);
        free(items);
        return list_fail(ctx, "list.full");
    }
    memcpy(inner_buf, ctx->inner, inner_len + 1);
    if (split_variadic_args(inner_buf, parts, max_parts, &count) != 0) {
        int32_t elem_lim = list_elem_limit(ctx);
        int arg_count = count_variadic_args_readonly(ctx->inner);
        int over = elem_lim > 0 && arg_count > elem_lim;
        free(inner_buf);
        free(parts);
        free(items);
        return list_fail(ctx, over ? "list.elems" : "list.pack.args");
    }
    if (count > list_elem_limit(ctx)) {
        free(inner_buf);
        free(parts);
        free(items);
        return list_fail(ctx, "list.elems");
    }
    for (i = 0; i < count; i++) {
        if (flat_native_parse_rhs(ctx, parts[i], &items[i]) != 0) {
            int j;
            for (j = 0; j < i; j++) {
                flat_native_parse_rhs_release(ctx, &items[j]);
            }
            list_fail(ctx, "list.pack.args");
            goto done;
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, count, &id) != 0) {
        for (i = 0; i < count; i++) {
            flat_native_parse_rhs_release(ctx, &items[i]);
        }
        list_fail(ctx, count > list_elem_limit(ctx) ? "list.elems" : "list.full");
        goto done;
    }
    for (i = 0; i < count; i++) {
        flat_native_parse_rhs_release(ctx, &items[i]);
    }
    rc = flat_value_set_list(ctx->out, id);
    if (rc != 0) {
        list_fail(ctx, "list.pack");
    }
done:
    free(inner_buf);
    free(parts);
    free(items);
    return rc;
}

int flat_native_list_push(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue item;
    uint32_t new_id;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.push");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.push.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.push.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &item) != 0) {
        list_fail(ctx, "list.push.args");
        goto out;
    }
    if (flat_list_push_copy(ctx->coll, ctx->pool, list_v.u.coll_id, &item, &new_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "push");
        goto out;
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.push");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_get(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue idx_v;
    int ix;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.get");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.get.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.get.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &idx_v) != 0 || idx_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.get.args");
        goto out;
    }
    if (list_resolve_elem_index(ctx, list_v.u.coll_id, &idx_v, &ix) != 0 ||
        flat_list_get(ctx->coll, list_v.u.coll_id, ix, ctx->out) != 0) {
        list_fail(ctx, "list.get.range");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_len(FlatNativeCtx *ctx) {
    FlatValue list_v;
    int len;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.len");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (flat_native_parse_expr(ctx, ctx->inner, &list_v) != 0 || list_v.tag != VAL_LIST) {
        return list_fail(ctx, "list.len.type");
    }
    if (flat_list_len(ctx->coll, list_v.u.coll_id, &len) != 0) {
        return list_fail(ctx, "list.len");
    }
    return flat_value_set_number(ctx->out, (double)len);
}

int flat_native_list_prepend(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue item;
    uint32_t new_id;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.prepend");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.prepend.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.prepend.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &item) != 0) {
        list_fail(ctx, "list.prepend.args");
        goto out;
    }
    if (flat_list_prepend_copy(ctx->coll, ctx->pool, list_v.u.coll_id, &item, &new_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "prepend");
        goto out;
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.prepend");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_insert(FlatNativeCtx *ctx) {
    char *list_s;
    char *idx_s;
    char *val_s;
    FlatValue list_v;
    FlatValue idx_v;
    FlatValue item;
    uint32_t new_id;
    int rc = -1;
    int ix;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.insert");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_three_args(inner_buf, &list_s, &idx_s, &val_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.insert.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, list_s, &list_v) != 0) {
        list_fail(ctx, "list.insert.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, idx_s, &idx_v) != 0 || idx_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.insert.args");
        goto out;
    }
    if (flat_native_parse_expr(ctx, val_s, &item) != 0) {
        list_fail(ctx, "list.insert.args");
        goto out;
    }
    if (list_resolve_insert_index(ctx, list_v.u.coll_id, &idx_v, &ix) != 0) {
        list_fail(ctx, "list.insert.range");
        goto out;
    }
    if (flat_list_insert_copy(ctx->coll, ctx->pool, list_v.u.coll_id, ix, &item, &new_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "insert");
        goto out;
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.insert");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_set(FlatNativeCtx *ctx) {
    char *list_s;
    char *idx_s;
    char *val_s;
    FlatValue list_v;
    FlatValue idx_v;
    FlatValue item;
    uint32_t new_id;
    int rc = -1;
    int ix;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.set");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_three_args(inner_buf, &list_s, &idx_s, &val_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.set.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, list_s, &list_v) != 0) {
        list_fail(ctx, "list.set.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, idx_s, &idx_v) != 0 || idx_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.set.args");
        goto out;
    }
    if (flat_native_parse_expr(ctx, val_s, &item) != 0) {
        list_fail(ctx, "list.set.args");
        goto out;
    }
    if (list_resolve_elem_index(ctx, list_v.u.coll_id, &idx_v, &ix) != 0) {
        list_fail(ctx, "list.set.range");
        goto out;
    }
    if (flat_list_set_copy(ctx->coll, ctx->pool, list_v.u.coll_id, ix, &item, &new_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "set");
        goto out;
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.set");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_index_of(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue needle;
    int ix;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.index_of");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.index_of.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.index_of.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &needle) != 0) {
        list_fail(ctx, "list.index_of.args");
        goto out;
    }
    if (flat_list_index_of(ctx->coll, ctx->pool, list_v.u.coll_id, &needle, &ix) != 0) {
        list_fail(ctx, "list.index_of");
        goto out;
    }
    if (flat_value_set_number(ctx->out, (double)ix) != 0) {
        list_fail(ctx, "list.index_of");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_contains(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue needle;
    int ix;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.contains");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.contains.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.contains.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &needle) != 0) {
        list_fail(ctx, "list.contains.args");
        goto out;
    }
    if (flat_list_index_of(ctx->coll, ctx->pool, list_v.u.coll_id, &needle, &ix) != 0) {
        list_fail(ctx, "list.contains");
        goto out;
    }
    if (flat_value_set_bool(ctx->out, ix >= 0) != 0) {
        list_fail(ctx, "list.contains");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_remove_at(FlatNativeCtx *ctx) {
    char *left;
    char *right;
    FlatValue list_v;
    FlatValue idx_v;
    uint32_t new_id;
    int rc = -1;
    int ix;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.remove_at");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &left, &right) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.remove_at.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, left, &list_v) != 0) {
        list_fail(ctx, "list.remove_at.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, right, &idx_v) != 0 || idx_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.remove_at.args");
        goto out;
    }
    if (list_resolve_elem_index(ctx, list_v.u.coll_id, &idx_v, &ix) != 0) {
        list_fail(ctx, "list.remove_at.range");
        goto out;
    }
    if (flat_list_remove_at_copy(ctx->coll, ctx->pool, list_v.u.coll_id, ix, &new_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "remove_at");
        goto out;
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.remove_at");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_slice(FlatNativeCtx *ctx) {
    char *list_s;
    char *start_s;
    char *end_s;
    FlatValue list_v;
    FlatValue start_v;
    FlatValue end_v;
    uint32_t new_id;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.slice");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_three_args(inner_buf, &list_s, &start_s, &end_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.slice.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, list_s, &list_v) != 0) {
        list_fail(ctx, "list.slice.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, start_s, &start_v) != 0 || start_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.slice.args");
        goto out;
    }
    if (flat_native_parse_expr(ctx, end_s, &end_v) != 0 || end_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.slice.args");
        goto out;
    }
    {
        int raw_start;
        int raw_end;
        int start_ix;
        int end_ix;
        int len;

        if (list_raw_index_from_value(&start_v, &raw_start) != 0 ||
            list_raw_index_from_value(&end_v, &raw_end) != 0) {
            list_fail(ctx, "list.slice.args");
            goto out;
        }
        if (flat_list_len(ctx->coll, list_v.u.coll_id, &len) != 0) {
            list_fail(ctx, "list.slice");
            goto out;
        }
        if (flat_list_slice_bound_resolve(raw_start, len, &start_ix) != 0 ||
            flat_list_slice_bound_resolve(raw_end, len, &end_ix) != 0) {
            list_fail(ctx, "list.slice.args");
            goto out;
        }
        if (flat_list_slice_copy(ctx->coll, ctx->pool, list_v.u.coll_id, start_ix, end_ix,
                                 &new_id) != 0) {
            list_cow_fail(ctx, list_v.u.coll_id, "slice");
            goto out;
        }
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.slice");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_splice(FlatNativeCtx *ctx) {
    char *list_s;
    char *start_s;
    char *count_s;
    FlatValue list_v;
    FlatValue start_v;
    FlatValue count_v;
    uint32_t new_id;
    int rc = -1;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.splice");
    }
    memset(&list_v, 0, sizeof list_v);
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_three_args(inner_buf, &list_s, &start_s, &count_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.splice.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_list_arg(ctx, list_s, &list_v) != 0) {
        list_fail(ctx, "list.splice.type");
        goto out;
    }
    if (flat_native_parse_expr(ctx, start_s, &start_v) != 0 || start_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.splice.args");
        goto out;
    }
    if (flat_native_parse_expr(ctx, count_s, &count_v) != 0 || count_v.tag != VAL_NUMBER) {
        list_fail(ctx, "list.splice.args");
        goto out;
    }
    {
        int start_ix;
        int count_ix;
        int raw_count;

        if (list_resolve_insert_index(ctx, list_v.u.coll_id, &start_v, &start_ix) != 0) {
            list_fail(ctx, "list.splice.args");
            goto out;
        }
        if (list_raw_index_from_value(&count_v, &raw_count) != 0 || raw_count < 0) {
            list_fail(ctx, "list.splice.args");
            goto out;
        }
        count_ix = raw_count;
        if (flat_list_splice_copy(ctx->coll, ctx->pool, list_v.u.coll_id, start_ix, count_ix,
                                  &new_id) != 0) {
            int len = 0;
            if (flat_list_len(ctx->coll, list_v.u.coll_id, &len) == 0 &&
                start_ix + count_ix > len) {
                list_fail(ctx, "list.splice.args");
            } else {
                list_cow_fail(ctx, list_v.u.coll_id, "splice");
            }
            goto out;
        }
    }
    if (flat_value_set_list(ctx->out, new_id) != 0) {
        list_fail(ctx, "list.splice");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

static int parse_whole_number_expr(FlatNativeCtx *ctx, const char *expr, double *out) {
    FlatValue v;
    if (flat_native_parse_expr(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER) {
        return -1;
    }
    *out = flat_number_as_f64(&v);
    if (!isfinite(*out) || *out != floor(*out)) {
        return -1;
    }
    return 0;
}

static int parse_nonneg_int_expr(FlatNativeCtx *ctx, const char *expr, int *out) {
    double n;
    if (parse_whole_number_expr(ctx, expr, &n) != 0 || n < 0.0 ||
        n > (double)INT_MAX) {
        return -1;
    }
    *out = (int)n;
    return 0;
}

/* 0 ok; -2 step; -3 elems overflow; -1 other (full/build) */
static int build_range_list(FlatNativeCtx *ctx, double start, double stop, double step,
                            const FlatSlotType *element_type, uint32_t *out_id) {
    FlatValue *items = NULL;
    int n;
    int i;
    double x;

    if (!ctx || !ctx->coll || !out_id) {
        return -1;
    }
    if (step == 0.0) {
        return -2;
    }
    if ((step > 0.0 && start >= stop) || (step < 0.0 && start <= stop)) {
        return flat_list_empty(ctx->coll, ctx->pool, out_id) != 0 ? -1 : 0;
    }
    n = 0;
    x = start;
    while (step > 0.0 ? x < stop : x > stop) {
        double next;
        if (n >= list_limit(ctx) || n >= INT_MAX) {
            return -3;
        }
        next = x + step;
        if (next == x) {
            return -3;
        }
        n++;
        x = next;
    }
    if (n == 0) {
        return flat_list_empty(ctx->coll, ctx->pool, out_id) != 0 ? -1 : 0;
    }
    if (list_alloc_count(n, sizeof(FlatValue), (void **)&items) != 0) {
        return -1;
    }
    x = start;
    for (i = 0; i < n; i++) {
        if (element_type) {
            FlatValue source;
            char panic[96] = {0};
            if (flat_value_set_number(&source, x) != 0 ||
                flat_number_coerce_for_slot(&source, element_type->kind, &items[i], panic,
                                            sizeof panic) != 0) {
                if (ctx->panic_detail[0] == '\0') {
                    snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%.63s",
                             panic[0] ? panic : "list.range.type");
                }
                free(items);
                return -4;
            }
        } else if (flat_value_set_number(&items[i], x) != 0) {
            free(items);
            return -1;
        }
        x += step;
    }
    i = flat_list_build(ctx->coll, ctx->pool, items, n, out_id);
    free(items);
    return i != 0 ? -1 : 0;
}

int flat_native_list_range(FlatNativeCtx *ctx) {
    char *parts[3];
    int argc;
    double start = 0.0;
    double stop;
    double step = 1.0;
    uint32_t id;
    int brc;
    FlatSlotType element_type;
    int has_element_type = 0;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.range");
    }
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_variadic_args(inner_buf, parts, 3, &argc) != 0 || argc < 1 || argc > 3) {
        free(inner_buf);
        return list_fail(ctx, "list.range.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (flat_native_tag_resolve_type(ctx, FLAT_NATIVE_LIST_RANGE, &element_type,
                                     &has_element_type) != 0) {
        free(inner_buf);
        return list_fail(ctx, "type.tag.not_accepted");
    }
    if (has_element_type &&
        (!flat_slot_type_is_numeric(&element_type) || element_type.list_rank != 0)) {
        free(inner_buf);
        return list_fail(ctx, "type.tag.not_accepted");
    }
    if (argc == 1) {
        if (parse_whole_number_expr(ctx, parts[0], &stop) != 0) {
            free(inner_buf);
            return list_fail(ctx, "list.range.args");
        }
    } else if (argc == 2) {
        if (parse_whole_number_expr(ctx, parts[0], &start) != 0 ||
            parse_whole_number_expr(ctx, parts[1], &stop) != 0) {
            free(inner_buf);
            return list_fail(ctx, "list.range.args");
        }
    } else {
        if (parse_whole_number_expr(ctx, parts[0], &start) != 0 ||
            parse_whole_number_expr(ctx, parts[1], &stop) != 0 ||
            parse_whole_number_expr(ctx, parts[2], &step) != 0) {
            free(inner_buf);
            return list_fail(ctx, "list.range.args");
        }
    }
    brc = build_range_list(ctx, start, stop, step, has_element_type ? &element_type : NULL, &id);
    free(inner_buf);
    if (brc == -2) {
        return list_fail(ctx, "list.range.step");
    }
    if (brc == -3) {
        return list_fail(ctx, "list.elems");
    }
    if (brc == -4) {
        return list_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "list.range.type");
    }
    if (brc != 0) {
        return list_fail(ctx, "list.full");
    }
    return flat_value_set_list(ctx->out, id);
}

int flat_native_list_repeat(FlatNativeCtx *ctx) {
    char *n_s;
    char *val_s;
    FlatValue val;
    FlatValue *items = NULL;
    int n;
    int i;
    uint32_t id;
    int rc;

    if (!ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.repeat");
    }
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &n_s, &val_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.repeat.args");
    }
    *ctx->io_status = FLAT_IO_OK;
    if (parse_nonneg_int_expr(ctx, n_s, &n) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.repeat.args");
    }
    if (n > list_limit(ctx)) {
        free(inner_buf);
        return list_fail(ctx, "list.elems");
    }
    if (flat_native_parse_expr(ctx, val_s, &val) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.repeat.args");
    }
    free(inner_buf);
    if (n == 0) {
        if (flat_list_empty(ctx->coll, ctx->pool, &id) != 0) {
            return list_fail(ctx, "list.full");
        }
        return flat_value_set_list(ctx->out, id);
    }
    if (list_alloc_count(n, sizeof(FlatValue), (void **)&items) != 0) {
        return list_fail(ctx, "list.full");
    }
    for (i = 0; i < n; i++) {
        items[i] = val;
    }
    rc = flat_list_build(ctx->coll, ctx->pool, items, n, &id);
    free(items);
    if (rc != 0) {
        return list_fail(ctx, "list.full");
    }
    return flat_value_set_list(ctx->out, id);
}

static int native_list_one(FlatNativeCtx *ctx, FlatValue *list_v) {
    if (!ctx || !list_v) {
        return -1;
    }
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    if (flat_native_parse_expr(ctx, ctx->inner, list_v) != 0 || list_v->tag != VAL_LIST) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return 0;
}

int flat_native_list_is_rect(FlatNativeCtx *ctx) {
    FlatValue list_v;
    FlatListShapeInfo info;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return -1;
    }
    if (native_list_one(ctx, &list_v) != 0) {
        return -1;
    }
    if (flat_list_shape_query(ctx->coll, list_v.u.coll_id, &info) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return flat_value_set_bool(ctx->out, info.rect ? 1 : 0);
}

int flat_native_list_dims(FlatNativeCtx *ctx) {
    FlatValue list_v;
    FlatListShapeInfo info;
    FlatValue items[FLAT_LIST_TYPED_MAX_RANK];
    int i;
    uint32_t id;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return -1;
    }
    if (native_list_one(ctx, &list_v) != 0) {
        return -1;
    }
    if (flat_list_shape_query(ctx->coll, list_v.u.coll_id, &info) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    if (!info.rect) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "type.list.not_rect");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    for (i = 0; i < (int)info.dims_n; i++) {
        if (flat_value_set_number(&items[i], (double)info.dims[i]) != 0) {
            *ctx->io_status = FLAT_IO_ERR;
            return -1;
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, (int)info.dims_n, &id) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.dims");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return flat_value_set_list(ctx->out, id);
}

int flat_native_list_rank(FlatNativeCtx *ctx) {
    FlatValue list_v;
    FlatListShapeInfo info;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return -1;
    }
    if (native_list_one(ctx, &list_v) != 0) {
        return -1;
    }
    if (flat_list_shape_query(ctx->coll, list_v.u.coll_id, &info) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    if (!info.rect) {
        return flat_value_set_number(ctx->out, 0.0);
    }
    return flat_value_set_number(ctx->out, (double)info.rank);
}

int flat_native_list_is_matrix(FlatNativeCtx *ctx) {
    FlatValue list_v;
    FlatListShapeInfo info;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return -1;
    }
    if (native_list_one(ctx, &list_v) != 0) {
        return -1;
    }
    if (flat_list_shape_query(ctx->coll, list_v.u.coll_id, &info) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return flat_value_set_bool(ctx->out, flat_list_shape_info_is_matrix(&info) ? 1 : 0);
}

int flat_native_list_is_vector(FlatNativeCtx *ctx) {
    FlatValue list_v;
    FlatListShapeInfo info;

    if (!ctx->out || !ctx->io_status || !ctx->coll) {
        return -1;
    }
    if (native_list_one(ctx, &list_v) != 0) {
        return -1;
    }
    if (flat_list_shape_query(ctx->coll, list_v.u.coll_id, &info) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.shape");
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return flat_value_set_bool(ctx->out, flat_list_shape_info_is_vector(&info) ? 1 : 0);
}

typedef struct {
    FlatNativeCtx *ctx;
    uint32_t list_id;
    int desc;
    int incompatible;
} ListSortCtx;

static int list_sort_kind_order(const FlatValue *v) {
    if (!v) {
        return -1;
    }
    switch (v->tag) {
    case VAL_NULL:
        return 0;
    case VAL_BOOL:
        return 1;
    case VAL_NUMBER:
        return 2;
    case VAL_STR_INLINE:
    case VAL_STR_REF:
        return 3;
    default:
        return -1;
    }
}

static int list_sort_cmp_values(FlatNativeCtx *ctx, const FlatValue *a, const FlatValue *b) {
    int ka;
    int kb;
    char panic[32];
    char sa[FLAT_INLINE_STR_MAX + 1];
    char sb[FLAT_INLINE_STR_MAX + 1];

    ka = list_sort_kind_order(a);
    kb = list_sort_kind_order(b);
    if (ka < 0 || kb < 0) {
        return -2;
    }
    if (ka != kb) {
        return -2;
    }
    switch (a->tag) {
    case VAL_NULL:
        return 0;
    case VAL_BOOL:
        return (int)a->u.boolean - (int)b->u.boolean;
    case VAL_NUMBER:
        if (flat_number_has_nan(a) || flat_number_has_nan(b)) {
            return -2;
        }
        if (flat_number_compare_rel(a, b, 3, panic, sizeof panic)) {
            return 1;
        }
        if (flat_number_compare_rel(a, b, 4, panic, sizeof panic)) {
            return -1;
        }
        return 0;
    case VAL_STR_INLINE:
    case VAL_STR_REF:
        if (flat_value_get_cstr(a, ctx->pool, sa, sizeof sa) != 0 ||
            flat_value_get_cstr(b, ctx->pool, sb, sizeof sb) != 0) {
            return -2;
        }
        if (strcmp(sa, sb) < 0) {
            return -1;
        }
        if (strcmp(sa, sb) > 0) {
            return 1;
        }
        return 0;
    default:
        return -2;
    }
}

static int list_sort_cmp_indices(int ia, int ib, void *arg) {
    ListSortCtx *sc = (ListSortCtx *)arg;
    FlatValue va;
    FlatValue vb;
    int c;

    if (!sc || sc->incompatible) {
        return 0;
    }
    if (flat_list_get(sc->ctx->coll, sc->list_id, ia, &va) != 0 ||
        flat_list_get(sc->ctx->coll, sc->list_id, ib, &vb) != 0) {
        sc->incompatible = 1;
        return 0;
    }
    c = list_sort_cmp_values(sc->ctx, &va, &vb);
    if (c == -2) {
        sc->incompatible = 1;
        return 0;
    }
    if (sc->desc) {
        c = -c;
    }
    if (c != 0) {
        return c;
    }
    return ia - ib;
}

static void list_sort_merge_indices(int *idx, int *tmp, int left, int right,
                                    int (*cmp)(int, int, void *), void *arg) {
    int mid;
    int i;
    int j;
    int k;

    if (right - left <= 1) {
        return;
    }
    mid = left + (right - left) / 2;
    list_sort_merge_indices(idx, tmp, left, mid, cmp, arg);
    list_sort_merge_indices(idx, tmp, mid, right, cmp, arg);
    i = left;
    j = mid;
    k = left;
    while (i < mid && j < right) {
        if (cmp(idx[i], idx[j], arg) <= 0) {
            tmp[k++] = idx[i++];
        } else {
            tmp[k++] = idx[j++];
        }
    }
    while (i < mid) {
        tmp[k++] = idx[i++];
    }
    while (j < right) {
        tmp[k++] = idx[j++];
    }
    memcpy(idx + left, tmp + left, (size_t)(right - left) * sizeof(int));
}

static int list_sort_indices_stable(int *idx, int n, int (*cmp)(int, int, void *), void *arg) {
    int *tmp = NULL;

    if (n <= 1) {
        return 0;
    }
    if (list_alloc_count(n, sizeof(int), (void **)&tmp) != 0) {
        return -1;
    }
    list_sort_merge_indices(idx, tmp, 0, n, cmp, arg);
    free(tmp);
    return 0;
}

static int list_build_permutation(FlatNativeCtx *ctx, uint32_t list_id, const int *idx, int n,
                                  uint32_t *out_id) {
    FlatValue *items = NULL;
    int i;
    int rc;

    if (n < 0 || n > list_limit(ctx)) {
        return -1;
    }
    if (list_alloc_count(n, sizeof(FlatValue), (void **)&items) != 0) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (flat_list_get(ctx->coll, list_id, idx[i], &items[i]) != 0) {
            free(items);
            return -1;
        }
    }
    rc = flat_list_build(ctx->coll, ctx->pool, items, n, out_id);
    free(items);
    return rc;
}

static int list_sort_prepare_indices(FlatNativeCtx *ctx, uint32_t list_id, int desc,
                                      uint32_t native_id, int *idx, int *out_n) {
    ListSortCtx sc;
    int len;
    int i;

    if (!ctx || !idx || !out_n) {
        return -1;
    }
    if (flat_list_len(ctx->coll, list_id, &len) != 0) {
        return -1;
    }
    if (len > list_limit(ctx)) {
        return -1;
    }
  *out_n = len;
    for (i = 0; i < len; i++) {
        idx[i] = i;
    }
    memset(&sc, 0, sizeof sc);
    sc.ctx = ctx;
    sc.list_id = list_id;
    sc.desc = desc ? 1 : 0;
    if (list_sort_indices_stable(idx, len, list_sort_cmp_indices, &sc) != 0) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.full");
        return -1;
    }
    if (sc.incompatible) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "list.sort.incompatible");
        return -1;
    }
    (void)native_id;
    return 0;
}

static int list_sort_resolve_desc(FlatNativeCtx *ctx, uint16_t native_id, int *desc_out) {
    if (desc_out) {
        *desc_out = 0;
    }
    if (flat_native_tag_resolve_sort_order(ctx, native_id, desc_out) != 0) {
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    return 0;
}

int flat_native_list_sort(FlatNativeCtx *ctx) {
    FlatValue list_v;
    int *idx = NULL;
    int n;
    int desc = 0;
    uint32_t out_id;
    int rc = -1;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.sort");
    }
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    if (list_sort_resolve_desc(ctx, FLAT_NATIVE_LIST_SORT, &desc) != 0) {
        return -1;
    }
    memset(&list_v, 0, sizeof list_v);
    if (!ctx->inner || ctx->inner[0] == '\0') {
        return list_fail(ctx, "list.sort.args");
    }
    if (parse_list_arg(ctx, ctx->inner, &list_v) != 0) {
        return list_fail(ctx, "list.sort.type");
    }
    if (flat_list_len(ctx->coll, list_v.u.coll_id, &n) != 0) {
        list_fail(ctx, "list.sort");
        goto out;
    }
    if (n > list_limit(ctx)) {
        list_fail(ctx, "list.elems");
        goto out;
    }
    if (list_alloc_count(n, sizeof(int), (void **)&idx) != 0) {
        list_fail(ctx, "list.full");
        goto out;
    }
    if (list_sort_prepare_indices(ctx, list_v.u.coll_id, desc, FLAT_NATIVE_LIST_SORT, idx, &n) !=
        0) {
        *ctx->io_status = FLAT_IO_ERR;
        goto out;
    }
    if (list_build_permutation(ctx, list_v.u.coll_id, idx, n, &out_id) != 0) {
        list_cow_fail(ctx, list_v.u.coll_id, "sort");
        goto out;
    }
    if (flat_value_set_list(ctx->out, out_id) != 0) {
        list_fail(ctx, "list.sort");
        goto out;
    }
    rc = 0;
out:
    free(idx);
    flat_native_parse_rhs_release(ctx, &list_v);
    return rc;
}

int flat_native_list_sort_multi(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char **parts = NULL;
    FlatValue *lists = NULL;
    uint32_t *list_ids = NULL;
    FlatValue *outer = NULL;
    int count = 0;
    int parsed_count = 0;
    int max_parts;
    int len;
    int len0;
    int desc = 0;
    int *idx = NULL;
    int n;
    int i;
    uint32_t outer_id;
    size_t inner_len;
    int rc = -1;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.sort_multi");
    }
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    if (list_sort_resolve_desc(ctx, FLAT_NATIVE_LIST_SORT_MULTI, &desc) != 0) {
        return -1;
    }
    if (!ctx->inner || ctx->inner[0] == '\0') {
        return list_fail(ctx, "list.sort_multi.args");
    }
    inner_len = strlen(ctx->inner);
    if (inner_len >= (size_t)INT_MAX) {
        return list_fail(ctx, "list.sort_multi.args");
    }
    max_parts = (int)(inner_len + 1);
    if (max_parts < 2 ||
        list_alloc_count((int)inner_len + 1, sizeof(char), (void **)&inner_buf) != 0 ||
        list_alloc_count(max_parts, sizeof(char *), (void **)&parts) != 0 ||
        list_alloc_count(max_parts, sizeof(FlatValue), (void **)&lists) != 0 ||
        list_alloc_count(max_parts, sizeof(uint32_t), (void **)&list_ids) != 0 ||
        list_alloc_count(max_parts, sizeof(FlatValue), (void **)&outer) != 0) {
        list_fail(ctx, "list.full");
        goto done;
    }
    memcpy(inner_buf, ctx->inner, inner_len + 1);
    if (split_variadic_args(inner_buf, parts, max_parts, &count) != 0 || count < 2) {
        list_fail(ctx, "list.sort_multi.args");
        goto done;
    }
    if (count > list_limit(ctx)) {
        list_fail(ctx, "list.elems");
        goto done;
    }
    memset(lists, 0, (size_t)count * sizeof(FlatValue));
    for (i = 0; i < count; i++) {
        if (flat_native_parse_rhs(ctx, parts[i], &lists[i]) != 0) {
            list_fail(ctx, "list.sort_multi.type");
            goto done;
        }
        parsed_count++;
        if (lists[i].tag != VAL_LIST) {
            list_fail(ctx, "list.sort_multi.type");
            goto done;
        }
        list_ids[i] = lists[i].u.coll_id;
    }
    if (flat_list_len(ctx->coll, list_ids[0], &len0) != 0) {
        list_fail(ctx, "list.sort_multi.type");
        goto done;
    }
    for (i = 1; i < count; i++) {
        if (flat_list_len(ctx->coll, list_ids[i], &len) != 0 || len != len0) {
            list_fail(ctx, "list.sort_multi.len");
            goto done;
        }
    }
    if (len0 > list_limit(ctx) || list_alloc_count(len0, sizeof(int), (void **)&idx) != 0) {
        list_fail(ctx, len0 > list_limit(ctx) ? "list.elems" : "list.full");
        goto done;
    }
    if (list_sort_prepare_indices(ctx, list_ids[0], desc, FLAT_NATIVE_LIST_SORT_MULTI, idx, &n) !=
        0) {
        *ctx->io_status = FLAT_IO_ERR;
        goto done;
    }
    for (i = 0; i < count; i++) {
        uint32_t col_id;
        if (list_build_permutation(ctx, list_ids[i], idx, n, &col_id) != 0) {
            list_cow_fail(ctx, list_ids[i], "sort_multi");
            goto done;
        }
        if (flat_value_set_list(&outer[i], col_id) != 0) {
            list_fail(ctx, "list.sort_multi");
            goto done;
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, outer, count, &outer_id) != 0) {
        list_cow_fail(ctx, list_ids[0], "sort_multi");
        goto done;
    }
    rc = flat_value_set_list(ctx->out, outer_id);
done:
    free(idx);
    for (i = 0; i < parsed_count; i++) {
        flat_native_parse_rhs_release(ctx, &lists[i]);
    }
    free(inner_buf);
    free(parts);
    free(lists);
    free(list_ids);
    free(outer);
    return rc;
}

static int sort_rows_field_key(FlatNativeCtx *ctx, const char *expr, char *key, size_t key_sz) {
    FlatValue fv;
    const char *p;

    if (!expr || !key || key_sz == 0) {
        return -1;
    }
    if (flat_native_parse_expr(ctx, expr, &fv) != 0) {
        return -1;
    }
    if (fv.tag != VAL_STR_INLINE && fv.tag != VAL_STR_REF) {
        return -1;
    }
    if (flat_value_get_cstr(&fv, ctx->pool, key, key_sz) != 0) {
        return -1;
    }
    if (key[0] == '\0' || strchr(key, '.') != NULL) {
        return -1;
    }
    for (p = key; *p; p++) {
        if (!(isalnum((unsigned char)*p) || *p == '_')) {
            return -1;
        }
    }
    return 0;
}

typedef struct {
    FlatNativeCtx *ctx;
    uint32_t list_id;
    const char *field;
    int desc;
    int incompatible;
} ListSortRowsCtx;

static int list_sort_rows_cmp_indices(int ia, int ib, void *arg) {
    ListSortRowsCtx *sc = (ListSortRowsCtx *)arg;
    FlatValue row_a;
    FlatValue row_b;
    FlatValue ka;
    FlatValue kb;
    int c;

    if (!sc || sc->incompatible) {
        return 0;
    }
    if (flat_list_get(sc->ctx->coll, sc->list_id, ia, &row_a) != 0 ||
        flat_list_get(sc->ctx->coll, sc->list_id, ib, &row_b) != 0) {
        sc->incompatible = 1;
        return 0;
    }
    if (row_a.tag != VAL_OBJECT || row_b.tag != VAL_OBJECT) {
        snprintf(sc->ctx->panic_detail, sizeof sc->ctx->panic_detail, "list.sort_rows.type");
        sc->incompatible = 1;
        return 0;
    }
    if (flat_obj_get(sc->ctx->coll, row_a.u.coll_id, sc->field, &ka) != 0 ||
        flat_obj_get(sc->ctx->coll, row_b.u.coll_id, sc->field, &kb) != 0) {
        snprintf(sc->ctx->panic_detail, sizeof sc->ctx->panic_detail, "list.sort_rows.field");
        sc->incompatible = 1;
        return 0;
    }
    c = list_sort_cmp_values(sc->ctx, &ka, &kb);
    if (c == -2) {
        snprintf(sc->ctx->panic_detail, sizeof sc->ctx->panic_detail, "list.sort.incompatible");
        sc->incompatible = 1;
        return 0;
    }
    if (sc->desc) {
        c = -c;
    }
    if (c != 0) {
        return c;
    }
    return ia - ib;
}

int flat_native_list_sort_rows(FlatNativeCtx *ctx) {
    char *rows_s;
    char *field_s;
    char field_key[FLAT_OBJ_KEY_MAX + 1];
    FlatValue rows_v;
    int desc = 0;
    ListSortRowsCtx sc;
    int *idx = NULL;
    int n;
    uint32_t out_id;
    int rc = -1;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->coll) {
        return list_fail(ctx, "list.sort_rows");
    }
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    if (list_sort_resolve_desc(ctx, FLAT_NATIVE_LIST_SORT_ROWS, &desc) != 0) {
        return -1;
    }
    memset(&rows_v, 0, sizeof rows_v);
    if (!ctx->inner || ctx->inner[0] == '\0') {
        return list_fail(ctx, "list.sort_rows.args");
    }
    char *inner_buf = NULL;
    if (list_inner_copy(ctx->inner, &inner_buf) != 0) {
        return list_fail(ctx, "list.full");
    }
    if (split_two_args(inner_buf, &rows_s, &field_s) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.sort_rows.args");
    }
    if (parse_list_arg(ctx, rows_s, &rows_v) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.sort_rows.type");
    }
    if (sort_rows_field_key(ctx, field_s, field_key, sizeof field_key) != 0) {
        free(inner_buf);
        return list_fail(ctx, "list.sort_rows.field");
    }
    free(inner_buf);
    inner_buf = NULL;
    memset(&sc, 0, sizeof sc);
    sc.ctx = ctx;
    sc.list_id = rows_v.u.coll_id;
    sc.field = field_key;
    sc.desc = desc ? 1 : 0;
    if (flat_list_len(ctx->coll, rows_v.u.coll_id, &n) != 0) {
        goto out;
    }
    if (n > list_limit(ctx)) {
        list_fail(ctx, "list.elems");
        goto out;
    }
    if (list_alloc_count(n, sizeof(int), (void **)&idx) != 0) {
        list_fail(ctx, "list.full");
        goto out;
    }
    {
        int i;
        for (i = 0; i < n; i++) {
            idx[i] = i;
        }
    }
    if (list_sort_indices_stable(idx, n, list_sort_rows_cmp_indices, &sc) != 0) {
        list_fail(ctx, "list.full");
        goto out;
    }
    if (sc.incompatible) {
        *ctx->io_status = FLAT_IO_ERR;
        goto out;
    }
    if (list_build_permutation(ctx, rows_v.u.coll_id, idx, n, &out_id) != 0) {
        list_cow_fail(ctx, rows_v.u.coll_id, "sort_rows");
        goto out;
    }
    if (flat_value_set_list(ctx->out, out_id) != 0) {
        list_fail(ctx, "list.sort_rows");
        goto out;
    }
    rc = 0;
out:
    free(inner_buf);
    free(idx);
    flat_native_parse_rhs_release(ctx, &rows_v);
    return rc;
}
