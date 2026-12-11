#include "flat_native.h"
#include <stdlib.h>
#include <string.h>

void flat_external_error_clear(FlatExternalError *error) {
    if (!error) return;
    free(error->message);
    memset(error, 0, sizeof(*error));
}

int flat_external_error_set(FlatExternalError *error, const char *source, const char *message,
                            int has_code, int64_t code, int has_code2, int64_t code2) {
    char *copy = NULL;
    if (!error) return -1;
    if (message) {
        size_t n = strlen(message);
        copy = (char *)malloc(n + 1);
        if (!copy) return -1;
        memcpy(copy, message, n + 1);
    }
    free(error->message);
    error->message = copy;
    snprintf(error->source, sizeof(error->source), "%s", source ? source : "");
    error->has_code = has_code ? 1 : 0;
    error->code = code;
    error->has_code2 = has_code2 ? 1 : 0;
    error->code2 = code2;
    return 0;
}

static int panic_ext_no_args(FlatNativeCtx *ctx) {
    const char *p;
    if (!ctx || !ctx->inner) return -1;
    p = ctx->inner;
    while (*p == ' ' || *p == '\t') ++p;
    return *p == '\0' ? 0 : -1;
}

static int panic_ext_string(FlatNativeCtx *ctx, const char *s, int present) {
    size_t n;
    uint32_t id;
    if (!present) return flat_value_set_null(ctx->out);
    if (!s) s = "";
    n = strlen(s);
    if (n <= FLAT_INLINE_STR_MAX) return flat_value_set_str_inline(ctx->out, s, n);
    if (flat_pool_alloc_copy(ctx->pool, s, n, &id) != 0) return -1;
    if (flat_value_set_str_ref(ctx->out, id) != 0) {
        flat_pool_release(ctx->pool, id);
        return -1;
    }
    return 0;
}

static int panic_ext_number(FlatNativeCtx *ctx, int present, int64_t n) {
    if (!present) return flat_value_set_null(ctx->out);
    return flat_value_set_number(ctx->out, (double)n);
}

int flat_native_panic_is_ext(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->out || panic_ext_no_args(ctx) != 0) return -1;
    { int rc = flat_value_set_bool(ctx->out, ctx->external_error && ctx->external_error->message != NULL); if (rc == 0 && ctx->io_status) *ctx->io_status = FLAT_IO_OK; return rc; }
}
int flat_native_panic_ext_error(FlatNativeCtx *ctx) {
    FlatExternalError *e;
    if (!ctx || !ctx->out || panic_ext_no_args(ctx) != 0) return -1;
    e = ctx->external_error;
    { int rc = panic_ext_string(ctx, e ? e->message : NULL, e && e->message); if (rc == 0 && ctx->io_status) *ctx->io_status = FLAT_IO_OK; return rc; }
}
int flat_native_panic_ext_err_code(FlatNativeCtx *ctx) {
    FlatExternalError *e;
    if (!ctx || !ctx->out || panic_ext_no_args(ctx) != 0) return -1;
    e = ctx->external_error;
    { int rc = panic_ext_number(ctx, e && e->has_code, e ? e->code : 0); if (rc == 0 && ctx->io_status) *ctx->io_status = FLAT_IO_OK; return rc; }
}
int flat_native_panic_ext_err_code2(FlatNativeCtx *ctx) {
    FlatExternalError *e;
    if (!ctx || !ctx->out || panic_ext_no_args(ctx) != 0) return -1;
    e = ctx->external_error;
    { int rc = panic_ext_number(ctx, e && e->has_code2, e ? e->code2 : 0); if (rc == 0 && ctx->io_status) *ctx->io_status = FLAT_IO_OK; return rc; }
}
int flat_native_panic_ext_err_source(FlatNativeCtx *ctx) {
    FlatExternalError *e;
    if (!ctx || !ctx->out || panic_ext_no_args(ctx) != 0) return -1;
    e = ctx->external_error;
    { int rc = panic_ext_string(ctx, e ? e->source : NULL, e && e->message != NULL); if (rc == 0 && ctx->io_status) *ctx->io_status = FLAT_IO_OK; return rc; }
}
