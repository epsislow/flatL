#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"

#include <stdio.h>
#include <string.h>

static int sync_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static int sync_require_bridge(FlatNativeCtx *ctx) {
    return ctx && ctx->task_bridge && ctx->task_bridge->task_id != 0;
}

static int sync_parse_id(FlatNativeCtx *ctx, uint64_t *out_id) {
    FlatValue value;
    double number;
    if (!ctx || !ctx->inner || !out_id ||
        flat_native_parse_expr(ctx, ctx->inner, &value) != 0 || value.tag != VAL_NUMBER)
        return -1;
    number = flat_number_as_f64(&value);
    if (!(number >= 1.0) || number > 9007199254740991.0 ||
        number != (double)(uint64_t)number) return -1;
    *out_id = (uint64_t)number;
    return 0;
}

int flat_native_sync_mx_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || ctx->inner[0] ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_mx_create)
        return sync_fail(ctx, "sync.mxCreate.context");
    if (ctx->task_bridge->sync_mx_create(ctx->task_bridge->user,
                                        ctx->task_bridge->task_id, &id) != 0 || id == 0)
        return sync_fail(ctx, "sync.mxCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_mx_lock(FlatNativeCtx *ctx) {
    uint64_t id;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_mx_lock || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.mxLock.args");
    rc = ctx->task_bridge->sync_mx_lock(ctx->task_bridge->user,
                                       ctx->task_bridge->task_id, id);
    if (rc < 0) return sync_fail(ctx, "sync.mxLock.failed");
    if (rc == 1) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int sync_mx_id_call(FlatNativeCtx *ctx,
                           int (*callback)(void *, uint64_t, uint64_t),
                           const char *operation) {
    uint64_t id;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !callback || sync_parse_id(ctx, &id) != 0) {
        char reason[64];
        snprintf(reason, sizeof reason, "%s.args", operation);
        return sync_fail(ctx, reason);
    }
    if (callback(ctx->task_bridge->user, ctx->task_bridge->task_id, id) != 0) {
        char reason[64];
        snprintf(reason, sizeof reason, "%s.failed", operation);
        return sync_fail(ctx, reason);
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_mx_unlock(FlatNativeCtx *ctx) {
    return sync_mx_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_mx_unlock : NULL,
                           "sync.mxUnlock");
}

int flat_native_sync_mx_close(FlatNativeCtx *ctx) {
    return sync_mx_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_mx_close : NULL,
                           "sync.mxClose");
}

int flat_native_sync_mx_recover(FlatNativeCtx *ctx) {
    return sync_mx_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_mx_recover : NULL,
                           "sync.mxRecover");
}

int flat_native_sync_mx_state(FlatNativeCtx *ctx) {
    static const char *const states[] = {"UNLOCKED", "LOCKED", "POISONED", "RECOVERING"};
    uint64_t id;
    int state = -1;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_mx_state || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.mxState.args");
    if (ctx->task_bridge->sync_mx_state(ctx->task_bridge->user,
                                       ctx->task_bridge->task_id, id, &state) != 0 ||
        state < 0 || state >= (int)(sizeof states / sizeof states[0]))
        return sync_fail(ctx, "sync.mxState.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_str_inline(ctx->out, states[state], strlen(states[state]));
}

#define SYNC_NL_NAME_MAX 255

static int sync_parse_name(FlatNativeCtx *ctx, const char *expr,
                           char name[SYNC_NL_NAME_MAX + 1]) {
    FlatValue value;
    const uint8_t *bytes = NULL;
    size_t length = 0;
    if (!ctx || !expr || !name || !ctx->pool ||
        flat_native_parse_expr(ctx, expr, &value) != 0) return -1;
    if (value.tag == VAL_STR_INLINE) {
        bytes = (const uint8_t *)value.u.ins.bytes;
        length = value.u.ins.len;
    } else if (value.tag == VAL_STR_REF) {
        bytes = flat_pool_read(ctx->pool, value.u.ref_id, &length);
    } else return -1;
    if (!bytes || length == 0 || length > SYNC_NL_NAME_MAX ||
        memchr(bytes, '\0', length) != NULL) return -1;
    memcpy(name, bytes, length);
    name[length] = '\0';
    return 0;
}

static int sync_nl_call(FlatNativeCtx *ctx,
                        int (*callback)(void *, uint64_t, const char *),
                        const char *operation, int try_only) {
    char name[SYNC_NL_NAME_MAX + 1];
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !callback || sync_parse_name(ctx, ctx->inner, name) != 0) {
        char reason[64];
        snprintf(reason, sizeof reason, "%s.args", operation);
        return sync_fail(ctx, reason);
    }
    rc = callback(ctx->task_bridge->user, ctx->task_bridge->task_id, name);
    if (rc < 0) {
        char reason[64];
        snprintf(reason, sizeof reason, "%s.failed", operation);
        return sync_fail(ctx, reason);
    }
    if (!try_only && rc == 2) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc == 0);
}

int flat_native_sync_nl_lock(FlatNativeCtx *ctx) {
    return sync_nl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_nl_lock : NULL,
                        "sync.nlLock", 0);
}

int flat_native_sync_nl_try_lock(FlatNativeCtx *ctx) {
    return sync_nl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_nl_try_lock : NULL,
                        "sync.nlTryLock", 1);
}

int flat_native_sync_nl_unlock(FlatNativeCtx *ctx) {
    return sync_nl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_nl_unlock : NULL,
                        "sync.nlUnlock", 0);
}
