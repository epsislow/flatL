#include "flat_native.h"
#include "flat_task_native.h"
#include "flat_native_util.h"
#include "flat_number.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int uiweb_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static int uiweb_ok(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return 0;
}

static int uiweb_split(char *buf, char **parts, int max_parts, int *out_count) {
    char *p, *start;
    int depth = 0, count = 0;
    char quote = 0;
    int escaped = 0;
    if (!buf || !parts || !out_count) return -1;
    start = flat_native_trim(buf);
    if (!*start) { *out_count = 0; return 0; }
    parts[count++] = start;
    for (p = start; *p; ++p) {
        if (quote) {
            if (escaped) escaped = 0;
            else if (*p == '\\') escaped = 1;
            else if (*p == quote) quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '"') quote = *p;
        else if (*p == '(' || *p == '[' || *p == '{') depth++;
        else if (*p == ')' || *p == ']' || *p == '}') { if (--depth < 0) return -1; }
        else if (*p == ',' && depth == 0) {
            *p = '\0';
            if (count >= max_parts) return -1;
            start = flat_native_trim(p + 1);
            if (!*start) return -1;
            parts[count++] = start;
            p = start - 1;
        }
    }
    if (quote || depth) return -1;
    *out_count = count;
    return 0;
}

static int uiweb_parse(FlatNativeCtx *ctx, FlatValue *values, int expected) {
    char buf[FGIR_MAX_LINE];
    char *parts[3];
    int count = 0, i;
    if (!ctx || !ctx->inner || expected < 0 || expected > 3) return -1;
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (uiweb_split(buf, parts, 3, &count) != 0 || count != expected) return -1;
    if (expected) memset(values, 0, (size_t)expected * sizeof *values);
    for (i = 0; i < expected; ++i) {
        if (flat_native_parse_rhs(ctx, parts[i], &values[i]) != 0) {
            while (i > 0) flat_native_parse_rhs_release(ctx, &values[--i]);
            return -1;
        }
    }
    return 0;
}

static void uiweb_release(FlatNativeCtx *ctx, FlatValue *values, int count) {
    int i;
    for (i = 0; i < count; ++i) flat_native_parse_rhs_release(ctx, &values[i]);
}

static int uiweb_id(const FlatValue *value, uint64_t *out) {
    double n;
    if (!value || value->tag != VAL_NUMBER || !out) return -1;
    n = flat_number_as_f64(value);
    if (!(n >= 1.0) || n > 9007199254740991.0 || n != (double)(uint64_t)n) return -1;
    *out = (uint64_t)n;
    return 0;
}

static int uiweb_string(FlatNativeCtx *ctx, const FlatValue *value, char **out) {
    const uint8_t *data = NULL;
    size_t length = 0;
    char *copy;
    if (!ctx || !value || !out) return -1;
    if (value->tag == VAL_STR_INLINE) {
        data = (const uint8_t *)value->u.ins.bytes;
        length = value->u.ins.len;
    } else if (value->tag == VAL_STR_REF) {
        data = flat_pool_read(ctx->pool, value->u.ref_id, &length);
        if (!data) return -1;
    } else return -1;
    copy = (char *)malloc(length + 1u);
    if (!copy) return -1;
    if (length) memcpy(copy, data, length);
    copy[length] = '\0';
    *out = copy;
    return 0;
}

static int uiweb_context(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->task_bridge) return uiweb_fail(ctx, "uiweb.task.context");
    return 0;
}

int flat_native_uiweb_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, NULL, 0) != 0 ||
        !ctx->task_bridge->uiweb_create ||
        ctx->task_bridge->uiweb_create(ctx->task_bridge->user, ctx->task_bridge->task_id, &id) != 0 ||
        !id || id > 9007199254740991ULL) return uiweb_fail(ctx, "uiweb.create.failed");
    uiweb_ok(ctx);
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_uiweb_start(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, NULL, 0) != 0 ||
        !ctx->task_bridge->uiweb_start ||
        ctx->task_bridge->uiweb_start(ctx->task_bridge->user, ctx->task_bridge->task_id, &id) != 0 ||
        !id) return uiweb_fail(ctx, "uiweb.start.failed");
    uiweb_ok(ctx);
    return flat_value_set_number(ctx->out, (double)id);
}

static int uiweb_window_string_op(FlatNativeCtx *ctx, int is_eval) {
    FlatValue values[2];
    uint64_t window_id;
    char *text = NULL;
    int rc;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, values, 2) != 0)
        return uiweb_fail(ctx, is_eval ? "uiweb.evaljs.args" : "uiweb.html.args");
    if (uiweb_id(&values[0], &window_id) != 0 || uiweb_string(ctx, &values[1], &text) != 0) {
        uiweb_release(ctx, values, 2); free(text);
        return uiweb_fail(ctx, "uiweb.window.args");
    }
    if (is_eval)
        rc = ctx->task_bridge->uiweb_evaljs ? ctx->task_bridge->uiweb_evaljs(ctx->task_bridge->user, ctx->task_bridge->task_id, window_id, text) : -1;
    else
        rc = ctx->task_bridge->uiweb_html ? ctx->task_bridge->uiweb_html(ctx->task_bridge->user, ctx->task_bridge->task_id, window_id, text) : -1;
    free(text);
    uiweb_release(ctx, values, 2);
    if (rc != 0) return uiweb_fail(ctx, is_eval ? "uiweb.evaljs.failed" : "uiweb.html.failed");
    uiweb_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uiweb_title(FlatNativeCtx *ctx) {
    FlatValue values[2];
    uint64_t window_id;
    char *title = NULL;
    int rc;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, values, 2) != 0)
        return uiweb_fail(ctx, "uiweb.title.args");
    if (uiweb_id(&values[0], &window_id) != 0 || uiweb_string(ctx, &values[1], &title) != 0 || !title || !*title) {
        uiweb_release(ctx, values, 2); free(title);
        return uiweb_fail(ctx, "uiweb.title.args");
    }
    rc = ctx->task_bridge->uiweb_title
        ? ctx->task_bridge->uiweb_title(ctx->task_bridge->user, ctx->task_bridge->task_id, window_id, title) : -1;
    free(title);
    uiweb_release(ctx, values, 2);
    if (rc != 0) return uiweb_fail(ctx, "uiweb.title.failed");
    uiweb_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uiweb_html(FlatNativeCtx *ctx) { return uiweb_window_string_op(ctx, 0); }
int flat_native_uiweb_evaljs(FlatNativeCtx *ctx) { return uiweb_window_string_op(ctx, 1); }

static int uiweb_window_id_op(FlatNativeCtx *ctx, int close_window) {
    FlatValue value;
    uint64_t id;
    int rc;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, &value, 1) != 0) {
        return uiweb_fail(ctx, "uiweb.window.id");
    }
    if (uiweb_id(&value, &id) != 0) {
        flat_native_parse_rhs_release(ctx, &value);
        return uiweb_fail(ctx, "uiweb.window.id");
    }
    rc = close_window && ctx->task_bridge->uiweb_close
        ? ctx->task_bridge->uiweb_close(ctx->task_bridge->user, ctx->task_bridge->task_id, id) : -1;
    flat_native_parse_rhs_release(ctx, &value);
    if (rc != 0) return uiweb_fail(ctx, "uiweb.close.failed");
    uiweb_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uiweb_close(FlatNativeCtx *ctx) { return uiweb_window_id_op(ctx, 1); }

static int uiweb_runtime_op(FlatNativeCtx *ctx, int op) {
    FlatValue value;
    uint64_t id;
    int rc;
    if (!ctx || !ctx->out || uiweb_context(ctx) != 0 || uiweb_parse(ctx, &value, 1) != 0) {
        return uiweb_fail(ctx, "uiweb.runtime.id");
    }
    if (uiweb_id(&value, &id) != 0 || id != 1) {
        flat_native_parse_rhs_release(ctx, &value);
        return uiweb_fail(ctx, "uiweb.runtime.id");
    }
    if (op == 0) rc = ctx->task_bridge->uiweb_stop ? ctx->task_bridge->uiweb_stop(ctx->task_bridge->user, ctx->task_bridge->task_id, id) : -1;
    else if (op == 1) rc = ctx->task_bridge->uiweb_wait ? ctx->task_bridge->uiweb_wait(ctx->task_bridge->user, ctx->task_bridge->task_id, id) : -1;
    else {
        int state = -1;
        rc = ctx->task_bridge->uiweb_state ? ctx->task_bridge->uiweb_state(ctx->task_bridge->user, ctx->task_bridge->task_id, id, &state) : -1;
        flat_native_parse_rhs_release(ctx, &value);
        if (rc != 0 || state < 0 || state > 2) return uiweb_fail(ctx, "uiweb.state.failed");
        uiweb_ok(ctx);
        return flat_value_set_str_inline(ctx->out, state == 0 ? "created" : state == 1 ? "running" : "stopped", state == 0 ? 7 : state == 1 ? 7 : 7);
    }
    flat_native_parse_rhs_release(ctx, &value);
    if (rc == 1 && op == 1) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
        uiweb_ok(ctx);
        return flat_value_set_bool(ctx->out, 1);
    }
    if (rc != 0) return uiweb_fail(ctx, op == 0 ? "uiweb.stop.failed" : "uiweb.wait.failed");
    uiweb_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uiweb_stop(FlatNativeCtx *ctx) { return uiweb_runtime_op(ctx, 0); }
int flat_native_uiweb_wait(FlatNativeCtx *ctx) { return uiweb_runtime_op(ctx, 1); }
int flat_native_uiweb_state(FlatNativeCtx *ctx) { return uiweb_runtime_op(ctx, 2); }
