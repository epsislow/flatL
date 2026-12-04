#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

static int mq_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}
static int mq_split(char *buf, char **parts, int max, int *out_n) {
    char *p, *start; char quote = 0; int esc = 0, depth = 0, n = 0;
    if (!buf || !parts || !out_n || max < 1) return -1;
    start = flat_native_trim(buf); if (!*start) return -1; parts[n++] = start;
    for (p = start; *p; ++p) {
        if (quote) { if (esc) esc = 0; else if (*p == '\\') esc = 1; else if (*p == quote) quote = 0; continue; }
        if (*p == '\'' || *p == '"') quote = *p;
        else if (*p == '(' || *p == '[' || *p == '{') depth++;
        else if (*p == ')' || *p == ']' || *p == '}') { if (--depth < 0) return -1; }
        else if (*p == ',' && depth == 0) { *p = 0; if (n >= max) return -1; start = flat_native_trim(p + 1); if (!*start) return -1; parts[n++] = start; p = start - 1; }
    }
    if (quote || depth) return -1;
    *out_n = n;
    return 0;
}
static int mq_number(FlatNativeCtx *ctx, const char *expr, uint64_t *out, int allow_zero) {
    FlatValue v; double d;
    memset(&v, 0, sizeof v);
    if (!ctx || !expr || !out || flat_native_parse_expr(ctx, expr, &v) != 0) return -1;
    if (v.tag != VAL_NUMBER) { flat_value_release(ctx->coll, ctx->pool, &v); return -1; }
    d = flat_number_as_f64(&v);
    flat_value_release(ctx->coll, ctx->pool, &v);
    if (!(d >= (allow_zero ? 0.0 : 1.0)) || d > 9007199254740991.0 || d != (double)(uint64_t)d) return -1;
    *out = (uint64_t)d; return 0;
}
static int mq_id(FlatNativeCtx *ctx, const char *expr, uint64_t *out) { return mq_number(ctx, expr, out, 0); }
static int mq_context(FlatNativeCtx *ctx) { return ctx && ctx->task_bridge && ctx->task_bridge->task_id && ctx->pool && ctx->coll && ctx->out && ctx->io_status; }
int flat_native_mq_create(FlatNativeCtx *ctx) {
    uint64_t cap, id = 0;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_create || mq_number(ctx, ctx->inner, &cap, 0) || cap > SIZE_MAX)
        return mq_fail(ctx, "mq.create.args");
    if (ctx->task_bridge->mq_create(ctx->task_bridge->user, ctx->task_bridge->task_id, (size_t)cap, &id) || !id)
        return mq_fail(ctx, "mq.create.failed");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_number(ctx->out, (double)id);
}
int flat_native_mq_try_send(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2]; int n = 0, rc; uint64_t id; FlatValue payload;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_try_send) return mq_fail(ctx, "mq.trySend.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &id) || flat_native_parse_rhs(ctx, parts[1], &payload))
        return mq_fail(ctx, "mq.trySend.args");
    rc = ctx->task_bridge->mq_try_send(ctx->task_bridge->user, ctx->task_bridge->task_id, id,
                                       &payload, ctx->coll, ctx->pool, ctx->file_tbl);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc < 0 && rc != -2) return mq_fail(ctx, "mq.trySend.failed");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, rc == 0);
}
static int mq_one_id(FlatNativeCtx *ctx, int (*fn)(void *, uint64_t, uint64_t, size_t *), const char *name) {
    uint64_t id; size_t value = 0; int rc;
    if (!mq_context(ctx) || !ctx->inner || mq_id(ctx, ctx->inner, &id)) return mq_fail(ctx, "mq.args");
    rc = fn(ctx->task_bridge->user, ctx->task_bridge->task_id, id, &value);
    if (rc) return mq_fail(ctx, name);
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_number(ctx->out, (double)value);
}
int flat_native_mq_count(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->task_bridge || !ctx->task_bridge->mq_count) return mq_fail(ctx, "mq.count.context");
    return mq_one_id(ctx, ctx->task_bridge->mq_count, "mq.count.invalid");
}
int flat_native_mq_drop(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->task_bridge || !ctx->task_bridge->mq_drop) return mq_fail(ctx, "mq.drop.context");
    return mq_one_id(ctx, ctx->task_bridge->mq_drop, "mq.drop.invalid");
}
static int mq_lock_call(FlatNativeCtx *ctx, int (*fn)(void *, uint64_t, uint64_t), const char *why) {
    uint64_t id;
    if (!mq_context(ctx) || !ctx->inner || !fn || mq_id(ctx, ctx->inner, &id)) return mq_fail(ctx, "mq.lock.args");
    if (fn(ctx->task_bridge->user, ctx->task_bridge->task_id, id)) return mq_fail(ctx, why);
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}
int flat_native_mq_send_lock(FlatNativeCtx *ctx) { return mq_lock_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_send_lock : NULL, "mq.sendLock.failed"); }
int flat_native_mq_send_unlock(FlatNativeCtx *ctx) { return mq_lock_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_send_unlock : NULL, "mq.sendUnlock.failed"); }
int flat_native_mq_close(FlatNativeCtx *ctx) { return mq_lock_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_close : NULL, "mq.close-busy"); }

int flat_native_mq_try_receive(FlatNativeCtx *ctx) {
    static const char keys[2][FLAT_OBJ_KEY_MAX + 1] = { "messageId", "payload" };
    char buf[FGIR_MAX_LINE];
    uint64_t queue_id = 0, message_id = 0;
    FlatValue payload, values[2];
    uint32_t envelope_id = 0;
    int rc;
    memset(&payload, 0, sizeof payload);
    memset(values, 0, sizeof values);
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_try_receive)
        return mq_fail(ctx, "mq.tryReceive.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_id(ctx, buf, &queue_id)) return mq_fail(ctx, "mq.tryReceive.args");
    rc = ctx->task_bridge->mq_try_receive(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                          queue_id, ctx->coll, ctx->pool, ctx->file_tbl,
                                          &message_id, &payload);
    if (rc == 1) {
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_null(ctx->out);
    }
    if (rc != 0) return mq_fail(ctx, "mq.tryReceive.failed");
    if (!message_id || flat_value_set_number(&values[0], (double)message_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.tryReceive.envelope");
    }
    values[1] = payload;
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 2, &envelope_id) != 0 ||
        flat_value_set_object(ctx->out, envelope_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.tryReceive.memory");
    }
    /* The envelope now owns the payload reference. */
    flat_value_release(ctx->coll, ctx->pool, &payload);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}
