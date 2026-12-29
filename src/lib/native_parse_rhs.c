#include "flat_native.h"
#include "flat_native_util.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int flat_native_parse_expr(FlatNativeCtx *ctx, const char *expr, FlatValue *out) {
    size_t len;
    char *buf;
    int rc;

    if (!ctx || !expr || !out) return -1;
    len = strlen(expr);
    if (len == SIZE_MAX) return -1;
    buf = malloc(len + 1);
    if (!buf) return -1;
    memcpy(buf, expr, len + 1);
    rc = flat_value_parse_assign_rhs(flat_native_trim(buf), out, ctx->pool, ctx->coll,
                                     ctx->vars, ctx->var_count, ctx->var_names);
    free(buf);
    return rc;
}

int flat_native_parse_rhs(FlatNativeCtx *ctx, const char *expr, FlatValue *out) {
    size_t len;
    char *buf;
    int rc;

    if (!ctx || !expr || !out) return -1;
    len = strlen(expr);
    if (len == SIZE_MAX) return -1;
    buf = malloc(len + 1);
    if (!buf) return -1;
    memcpy(buf, expr, len + 1);
    rc = flat_value_parse_assign_rhs(flat_native_trim(buf), out, ctx->pool, ctx->coll,
                                     ctx->vars, ctx->var_count, ctx->var_names);
    free(buf);
    if (rc != 0) return -1;
    if (out->tag == VAL_LIST || out->tag == VAL_OBJECT) {
        flat_value_retain(ctx->coll, ctx->pool, out);
    }
    return 0;
}

void flat_native_parse_rhs_release(FlatNativeCtx *ctx, const FlatValue *v) {
    if (!ctx || !v) return;
    if (v->tag == VAL_LIST || v->tag == VAL_OBJECT) {
        flat_value_release(ctx->coll, ctx->pool, v);
    }
}
