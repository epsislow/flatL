#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include <stdio.h>
#include <stdlib.h>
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
int flat_native_mq_send(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2]; int n = 0, rc; uint64_t id; FlatValue payload;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_send)
        return mq_fail(ctx, "mq.send.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &id) ||
        flat_native_parse_rhs(ctx, parts[1], &payload) != 0)
        return mq_fail(ctx, "mq.send.args");
    rc = ctx->task_bridge->mq_send(ctx->task_bridge->user, ctx->task_bridge->task_id, id,
                                   &payload, ctx->coll, ctx->pool, ctx->file_tbl);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc < 0) {
        if (rc == -2) return mq_fail(ctx, "mq.send-locked");
        if (rc == -10) return mq_fail(ctx, "mq.wait.channel-transaction");
        if (rc == -11) return mq_fail(ctx, "mq.deadlock");
        return mq_fail(ctx, "mq.send.failed");
    }
    if (rc > 0) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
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

int flat_native_mq_receive(FlatNativeCtx *ctx) {
    static const char keys[2][FLAT_OBJ_KEY_MAX + 1] = { "messageId", "payload" };
    char buf[FGIR_MAX_LINE];
    uint64_t queue_id = 0, message_id = 0;
    FlatValue payload, values[2];
    uint32_t envelope_id = 0;
    int rc;
    memset(&payload, 0, sizeof payload);
    memset(values, 0, sizeof values);
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_receive)
        return mq_fail(ctx, "mq.receive.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_id(ctx, buf, &queue_id)) return mq_fail(ctx, "mq.receive.args");
    rc = ctx->task_bridge->mq_receive(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                      queue_id, ctx->coll, ctx->pool, ctx->file_tbl,
                                      &message_id, &payload);
    if (rc > 0) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_null(ctx->out);
    }
    if (rc != 0) {
        if (rc == -10) return mq_fail(ctx, "mq.wait.channel-transaction");
        if (rc == -11) return mq_fail(ctx, "mq.deadlock");
        return mq_fail(ctx, "mq.receive.failed");
    }
    if (!message_id || flat_value_set_number(&values[0], (double)message_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.receive.envelope");
    }
    values[1] = payload;
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 2, &envelope_id) != 0 ||
        flat_value_set_object(ctx->out, envelope_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.receive.memory");
    }
    flat_value_release(ctx->coll, ctx->pool, &payload);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_mq_receive_until(FlatNativeCtx *ctx) {
    static const char keys[2][FLAT_OBJ_KEY_MAX + 1] = { "messageId", "payload" };
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t queue_id = 0, timeout_ms = 0, message_id = 0;
    FlatValue payload, values[2];
    uint32_t envelope_id = 0;
    int n = 0, rc;
    memset(&payload, 0, sizeof payload);
    memset(values, 0, sizeof values);
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_receive_until)
        return mq_fail(ctx, "mq.receiveUntil.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) ||
        mq_number(ctx, parts[1], &timeout_ms, 1))
        return mq_fail(ctx, "mq.receiveUntil.args");
    rc = ctx->task_bridge->mq_receive_until(ctx->task_bridge->user,
            ctx->task_bridge->task_id, queue_id, timeout_ms, ctx->coll, ctx->pool,
            ctx->file_tbl, &message_id, &payload);
    if (rc == 1) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_null(ctx->out);
    }
    if (rc == 2) {
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_null(ctx->out);
    }
    if (rc != 0) {
        if (rc == -10) return mq_fail(ctx, "mq.wait.channel-transaction");
        if (rc == -11) return mq_fail(ctx, "mq.deadlock");
        return mq_fail(ctx, "mq.receiveUntil.failed");
    }
    if (!message_id || flat_value_set_number(&values[0], (double)message_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.receiveUntil.envelope");
    }
    values[1] = payload;
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 2, &envelope_id) != 0 ||
        flat_value_set_object(ctx->out, envelope_id) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &payload);
        return mq_fail(ctx, "mq.receiveUntil.memory");
    }
    flat_value_release(ctx->coll, ctx->pool, &payload);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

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


int flat_native_mq_ack(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2]; int n = 0;
    uint64_t queue_id, message_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_ack) return mq_fail(ctx, "mq.ack.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) || mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, "mq.ack.args");
    if (ctx->task_bridge->mq_ack(ctx->task_bridge->user, ctx->task_bridge->task_id, queue_id, message_id) != 0)
        return mq_fail(ctx, "mq.ack.not-owner");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}

int flat_native_mq_nack(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3]; int n = 0, requeue;
    uint64_t queue_id, message_id; FlatValue v;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_nack) return mq_fail(ctx, "mq.nack.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 3, &n) || n != 3 || mq_id(ctx, parts[0], &queue_id) || mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, "mq.nack.args");
    memset(&v, 0, sizeof v);
    if (flat_native_parse_expr(ctx, parts[2], &v) != 0 || v.tag != VAL_BOOL) {
        flat_value_release(ctx->coll, ctx->pool, &v); return mq_fail(ctx, "mq.nack.args");
    }
    requeue = v.u.boolean ? 1 : 0;
    flat_value_release(ctx->coll, ctx->pool, &v);
    if (ctx->task_bridge->mq_nack(ctx->task_bridge->user, ctx->task_bridge->task_id, queue_id, message_id, requeue) != 0)
        return mq_fail(ctx, "mq.nack.not-owner");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}

static const char *mq_reason_name(FlatMqNoReplyReason reason) {
    switch (reason) {
    case FLAT_MQ_NO_REPLY_OK: return "OK";
    case FLAT_MQ_NO_REPLY_FAIL: return "FAIL";
    case FLAT_MQ_NO_REPLY_PANIC: return "PANIC";
    case FLAT_MQ_NO_REPLY_CANCEL: return "CANCEL";
    default: return "UNKNOWN";
    }
}

int flat_native_mq_get_nrs(FlatNativeCtx *ctx) {
    static const char keys[4][FLAT_OBJ_KEY_MAX + 1] = {
        "messageId", "reason", "attempts", "consumerTaskId"
    };
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t queue_id, requested;
    size_t available = 0, count, i;
    FlatValue *items = NULL;
    uint32_t object_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_no_reply_count ||
        !ctx->task_bridge->mq_get_no_reply)
        return mq_fail(ctx, "mq.getNRs.context");
    {
        int n = 0;
        snprintf(buf, sizeof buf, "%s", ctx->inner);
        if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) ||
            mq_number(ctx, parts[1], &requested, 1)) return mq_fail(ctx, "mq.getNRs.args");
    }
    if (requested > 100000) return mq_fail(ctx, "mq.getNRs.count");
    if (ctx->task_bridge->mq_no_reply_count(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                            queue_id, &available) != 0)
        return mq_fail(ctx, "mq.getNRs.queue");
    count = available < (size_t)requested ? available : (size_t)requested;
    if (count) {
        items = (FlatValue *)calloc(count, sizeof *items);
        if (!items) return mq_fail(ctx, "mq.getNRs.memory");
    }
    for (i = 0; i < count; ++i) {
        FlatMqNoReplyInfo info;
        FlatValue values[4];
        memset(&info, 0, sizeof info);
        memset(values, 0, sizeof values);
        if (ctx->task_bridge->mq_get_no_reply(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                             queue_id, i, &info) != 0 ||
            flat_value_set_number(&values[0], (double)info.message_id) != 0 ||
            flat_value_set_str_inline(&values[1], mq_reason_name(info.reason), strlen(mq_reason_name(info.reason))) != 0 ||
            flat_value_set_number(&values[2], (double)info.attempts) != 0 ||
            flat_value_set_number(&values[3], (double)info.consumer_task_id) != 0 ||
            flat_obj_build(ctx->coll, ctx->pool, keys, values, 4, &object_id) != 0 ||
            flat_value_set_object(&items[i], object_id) != 0) {
            free(items);
            return mq_fail(ctx, "mq.getNRs.memory");
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, (int)count, &object_id) != 0) {
        free(items);
        return mq_fail(ctx, "mq.getNRs.memory");
    }
    free(items);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, object_id);
}

static int mq_admin_message_call(FlatNativeCtx *ctx,
                                 int (*fn)(void *, uint64_t, uint64_t, uint64_t),
                                 const char *name);

int flat_native_mq_get_dlqs(FlatNativeCtx *ctx) {
    static const char keys[4][FLAT_OBJ_KEY_MAX + 1] = {
        "messageId", "reason", "attempts", "consumerTaskId"
    };
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t queue_id, requested;
    size_t available = 0, count, i;
    FlatValue *items = NULL;
    uint32_t object_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_dlq_count ||
        !ctx->task_bridge->mq_get_dlq)
        return mq_fail(ctx, "mq.getDLQs.context");
    {
        int n = 0;
        snprintf(buf, sizeof buf, "%s", ctx->inner);
        if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) ||
            mq_number(ctx, parts[1], &requested, 1)) return mq_fail(ctx, "mq.getDLQs.args");
    }
    if (requested > 100000) return mq_fail(ctx, "mq.getDLQs.count");
    if (ctx->task_bridge->mq_dlq_count(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                       queue_id, &available) != 0)
        return mq_fail(ctx, "mq.getDLQs.queue");
    count = available < (size_t)requested ? available : (size_t)requested;
    if (count) {
        items = (FlatValue *)calloc(count, sizeof *items);
        if (!items) return mq_fail(ctx, "mq.getDLQs.memory");
    }
    for (i = 0; i < count; ++i) {
        FlatMqNoReplyInfo info;
        FlatValue values[4];
        const char *reason;
        memset(&info, 0, sizeof info); memset(values, 0, sizeof values);
        if (ctx->task_bridge->mq_get_dlq(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                        queue_id, i, &info) != 0) { free(items); return mq_fail(ctx, "mq.getDLQs.read"); }
        reason = mq_reason_name(info.reason);
        if (flat_value_set_number(&values[0], (double)info.message_id) != 0 ||
            flat_value_set_str_inline(&values[1], reason, strlen(reason)) != 0 ||
            flat_value_set_number(&values[2], (double)info.attempts) != 0 ||
            flat_value_set_number(&values[3], (double)info.consumer_task_id) != 0 ||
            flat_obj_build(ctx->coll, ctx->pool, keys, values, 4, &object_id) != 0 ||
            flat_value_set_object(&items[i], object_id) != 0) {
            free(items); return mq_fail(ctx, "mq.getDLQs.memory");
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, (int)count, &object_id) != 0) {
        free(items); return mq_fail(ctx, "mq.getDLQs.memory");
    }
    free(items); *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, object_id);
}

int flat_native_mq_get_dlq_by_id(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    int n = 0;
    uint64_t queue_id, message_id;
    FlatValue payload;
    memset(&payload, 0, sizeof payload);
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_get_dlq_by_id)
        return mq_fail(ctx, "mq.getDLQById.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) ||
        mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, "mq.getDLQById.args");
    if (ctx->task_bridge->mq_get_dlq_by_id(ctx->task_bridge->user, ctx->task_bridge->task_id,
            queue_id, message_id, ctx->coll, ctx->pool, ctx->file_tbl, &payload) != 0)
        return mq_fail(ctx, "mq.getDLQById.not-found");
    *ctx->io_status = FLAT_IO_OK;
    *ctx->out = payload;
    return 0;
}

int flat_native_mq_requeue_from_dlq(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3];
    int n = 0, rc;
    uint64_t dlq_id, message_id, destination_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_requeue_from_dlq)
        return mq_fail(ctx, "mq.requeueFromDLQ.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 3, &n) || n != 3 || mq_id(ctx, parts[0], &dlq_id) ||
        mq_id(ctx, parts[1], &message_id) || mq_id(ctx, parts[2], &destination_id))
        return mq_fail(ctx, "mq.requeueFromDLQ.args");
    rc = ctx->task_bridge->mq_requeue_from_dlq(ctx->task_bridge->user,
        ctx->task_bridge->task_id, dlq_id, message_id, destination_id);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc == 0);
}

int flat_native_mq_discard_dlq(FlatNativeCtx *ctx) {
    return mq_admin_message_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_discard_dlq : NULL,
                                 "mq.discardDLQ.failed");
}

int flat_native_mq_get_by_id(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    int n = 0;
    uint64_t queue_id, message_id;
    FlatValue payload;
    memset(&payload, 0, sizeof payload);
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_get_by_id)
        return mq_fail(ctx, "mq.getById.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) || mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, "mq.getById.args");
    if (ctx->task_bridge->mq_get_by_id(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                       queue_id, message_id, ctx->coll, ctx->pool, ctx->file_tbl,
                                       &payload) != 0)
        return mq_fail(ctx, "mq.getById.not-found");
    *ctx->io_status = FLAT_IO_OK;
    *ctx->out = payload;
    return 0;
}

static int mq_admin_message_call(FlatNativeCtx *ctx,
                                 int (*fn)(void *, uint64_t, uint64_t, uint64_t),
                                 const char *name) {
    char buf[FGIR_MAX_LINE], *parts[2];
    int n = 0;
    uint64_t queue_id, message_id;
    if (!mq_context(ctx) || !ctx->inner || !fn) return mq_fail(ctx, name);
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id) || mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, name);
    if (fn(ctx->task_bridge->user, ctx->task_bridge->task_id, queue_id, message_id) != 0)
        return mq_fail(ctx, name);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}
int flat_native_mq_requeue(FlatNativeCtx *ctx) {
    return mq_admin_message_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_requeue : NULL,
                                 "mq.requeue.failed");
}
int flat_native_mq_discard(FlatNativeCtx *ctx) {
    return mq_admin_message_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->mq_discard : NULL,
                                 "mq.discard.failed");
}


int flat_native_mq_set_retry_policy(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    FlatValue options;
    uint64_t queue_id, max_attempts = 0, retry_delay_ms = 0, backoff = 2, max_retry_delay_ms = 0;
    int n = 0, count = 0, i, found_max = 0;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_set_retry_policy)
        return mq_fail(ctx, "mq.setRetryPolicy.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 || mq_id(ctx, parts[0], &queue_id))
        return mq_fail(ctx, "mq.setRetryPolicy.args");
    memset(&options, 0, sizeof options);
    if (flat_native_parse_rhs(ctx, parts[1], &options) != 0 || options.tag != VAL_OBJECT ||
        flat_obj_len(ctx->coll, options.u.coll_id, &count) != 0 || count < 1 || count > 4) {
        flat_native_parse_rhs_release(ctx, &options);
        return mq_fail(ctx, "mq.setRetryPolicy.options");
    }
    for (i = 0; i < count; ++i) {
        const char *key = NULL;
        FlatValue value;
        double d;
        uint64_t parsed;
        memset(&value, 0, sizeof value);
        if (flat_obj_entry_at(ctx->coll, options.u.coll_id, i, &key, &value) != 0 ||
            !key || value.tag != VAL_NUMBER) {
            flat_native_parse_rhs_release(ctx, &options);
            return mq_fail(ctx, "mq.setRetryPolicy.options");
        }
        d = flat_number_as_f64(&value);
        if (!(d >= 0.0) || d > 9007199254740991.0 || d != (double)(uint64_t)d) {
            flat_native_parse_rhs_release(ctx, &options);
            return mq_fail(ctx, "mq.setRetryPolicy.value");
        }
        parsed = (uint64_t)d;
        if (strcmp(key, "maxAttempts") == 0) {
            max_attempts = parsed; found_max = 1;
        } else if (strcmp(key, "retryDelay") == 0) {
            retry_delay_ms = parsed;
        } else if (strcmp(key, "backoff") == 0) {
            if (parsed < 1 || parsed > 1000) {
                flat_native_parse_rhs_release(ctx, &options);
                return mq_fail(ctx, "mq.setRetryPolicy.backoff");
            }
            backoff = parsed;
        } else if (strcmp(key, "maxRetryDelay") == 0) {
            max_retry_delay_ms = parsed;
        } else {
            flat_native_parse_rhs_release(ctx, &options);
            return mq_fail(ctx, "mq.setRetryPolicy.options");
        }
    }
    flat_native_parse_rhs_release(ctx, &options);
    if (!found_max || ctx->task_bridge->mq_set_retry_policy(ctx->task_bridge->user,
            ctx->task_bridge->task_id, queue_id, max_attempts, retry_delay_ms,
            backoff, max_retry_delay_ms) != 0)
        return mq_fail(ctx, "mq.setRetryPolicy.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_mq_set_dead_letter_queue(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    int n = 0;
    uint64_t source_queue_id, dead_letter_queue_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_set_dead_letter_queue)
        return mq_fail(ctx, "mq.setDeadLetterQueue.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 ||
        mq_id(ctx, parts[0], &source_queue_id) || mq_id(ctx, parts[1], &dead_letter_queue_id))
        return mq_fail(ctx, "mq.setDeadLetterQueue.args");
    if (ctx->task_bridge->mq_set_dead_letter_queue(ctx->task_bridge->user,
            ctx->task_bridge->task_id, source_queue_id, dead_letter_queue_id) != 0)
        return mq_fail(ctx, "mq.setDeadLetterQueue.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_mq_dead_letter(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    int n = 0;
    uint64_t source_queue_id, message_id;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_dead_letter)
        return mq_fail(ctx, "mq.deadLetter.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 ||
        mq_id(ctx, parts[0], &source_queue_id) || mq_id(ctx, parts[1], &message_id))
        return mq_fail(ctx, "mq.deadLetter.args");
    {
        int rc = ctx->task_bridge->mq_dead_letter(ctx->task_bridge->user,
            ctx->task_bridge->task_id, source_queue_id, message_id);
        /* A full/unavailable DLQ is an expected backpressure result. The source
         * message remains NO_REPLY, so report false rather than panicking. */
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_bool(ctx->out, rc == 0);
    }
}


int flat_native_mq_stats(FlatNativeCtx *ctx) {
    static const char keys[7][FLAT_OBJ_KEY_MAX + 1] = {
        "capacity", "ready", "inFlight", "delayed", "noReply", "total", "available"
    };
    FlatMqState state;
    FlatValue values[7];
    uint32_t object_id = 0;
    uint64_t queue_id = 0;
    size_t i;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_state ||
        mq_id(ctx, ctx->inner, &queue_id))
        return mq_fail(ctx, "mq.stats.args");
    memset(&state, 0, sizeof state);
    memset(values, 0, sizeof values);
    if (ctx->task_bridge->mq_state(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                   queue_id, &state) != 0)
        return mq_fail(ctx, "mq.stats.queue");
    {
        const size_t counts[7] = { state.capacity, state.ready, state.in_flight,
                                   state.delayed, state.no_reply, state.total, state.available };
        for (i = 0; i < 7; ++i) {
            if (flat_value_set_number(&values[i], (double)counts[i]) != 0)
                return mq_fail(ctx, "mq.stats.memory");
        }
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 7, &object_id) != 0 ||
        flat_value_set_object(ctx->out, object_id) != 0)
        return mq_fail(ctx, "mq.stats.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}


int flat_native_mq_consumer_stats(FlatNativeCtx *ctx) {
    static const char keys[8][FLAT_OBJ_KEY_MAX + 1] = {
        "delivered", "acked", "nacked", "failed", "panicked", "cancelled", "noReply", "retried"
    };
    char buf[FGIR_MAX_LINE], *parts[2];
    FlatMqConsumerStats stats;
    FlatValue values[8];
    uint32_t object_id = 0;
    uint64_t queue_id = 0, consumer_id = 0;
    uint64_t mutable_counts[8];
    size_t i;
    int n = 0;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_consumer_stats)
        return mq_fail(ctx, "mq.consumerStats.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (mq_split(buf, parts, 2, &n) || n != 2 ||
        mq_id(ctx, parts[0], &queue_id) || mq_id(ctx, parts[1], &consumer_id))
        return mq_fail(ctx, "mq.consumerStats.args");
    memset(&stats, 0, sizeof stats);
    memset(values, 0, sizeof values);
    if (ctx->task_bridge->mq_consumer_stats(ctx->task_bridge->user, ctx->task_bridge->task_id,
            queue_id, consumer_id, &stats) != 0)
        return mq_fail(ctx, "mq.consumerStats.queue");
    mutable_counts[0] = stats.delivered; mutable_counts[1] = stats.acked;
    mutable_counts[2] = stats.nacked; mutable_counts[3] = stats.failed;
    mutable_counts[4] = stats.panicked; mutable_counts[5] = stats.cancelled;
    mutable_counts[6] = stats.no_reply; mutable_counts[7] = stats.retried;
    for (i = 0; i < 8; ++i) {
        if (flat_value_set_number(&values[i], (double)mutable_counts[i]) != 0)
            return mq_fail(ctx, "mq.consumerStats.memory");
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 8, &object_id) != 0 ||
        flat_value_set_object(ctx->out, object_id) != 0)
        return mq_fail(ctx, "mq.consumerStats.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}


int flat_native_mq_retry_stats(FlatNativeCtx *ctx) {
    static const char keys[6][FLAT_OBJ_KEY_MAX + 1] = {
        "scheduled", "pending", "promoted", "exhausted", "failed", "panicked"
    };
    FlatMqRetryStats stats;
    FlatValue values[6];
    uint64_t counts[6];
    uint32_t object_id = 0;
    uint64_t queue_id = 0;
    size_t i;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_retry_stats ||
        mq_id(ctx, ctx->inner, &queue_id))
        return mq_fail(ctx, "mq.retryStats.args");
    memset(&stats, 0, sizeof stats);
    memset(values, 0, sizeof values);
    if (ctx->task_bridge->mq_retry_stats(ctx->task_bridge->user, ctx->task_bridge->task_id,
            queue_id, &stats) != 0)
        return mq_fail(ctx, "mq.retryStats.queue");
    counts[0] = stats.scheduled; counts[1] = stats.pending;
    counts[2] = stats.promoted; counts[3] = stats.exhausted;
    counts[4] = stats.failed; counts[5] = stats.panicked;
    for (i = 0; i < 6; ++i) {
        if (flat_value_set_number(&values[i], (double)counts[i]) != 0)
            return mq_fail(ctx, "mq.retryStats.memory");
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 6, &object_id) != 0 ||
        flat_value_set_object(ctx->out, object_id) != 0)
        return mq_fail(ctx, "mq.retryStats.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}


int flat_native_mq_dlq_stats(FlatNativeCtx *ctx) {
    static const char keys[4][FLAT_OBJ_KEY_MAX + 1] = {
        "received", "pending", "requeued", "discarded"
    };
    FlatMqDlqStats stats;
    FlatValue values[4];
    uint64_t counts[4];
    uint32_t object_id = 0;
    uint64_t queue_id = 0;
    size_t i;
    if (!mq_context(ctx) || !ctx->inner || !ctx->task_bridge->mq_dlq_stats ||
        mq_id(ctx, ctx->inner, &queue_id))
        return mq_fail(ctx, "mq.dlqStats.args");
    memset(&stats, 0, sizeof stats);
    memset(values, 0, sizeof values);
    if (ctx->task_bridge->mq_dlq_stats(ctx->task_bridge->user, ctx->task_bridge->task_id,
            queue_id, &stats) != 0)
        return mq_fail(ctx, "mq.dlqStats.queue");
    counts[0] = stats.received; counts[1] = stats.pending;
    counts[2] = stats.requeued; counts[3] = stats.discarded;
    for (i = 0; i < 4; ++i) {
        if (flat_value_set_number(&values[i], (double)counts[i]) != 0)
            return mq_fail(ctx, "mq.dlqStats.memory");
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 4, &object_id) != 0 ||
        flat_value_set_object(ctx->out, object_id) != 0)
        return mq_fail(ctx, "mq.dlqStats.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}
