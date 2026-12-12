#include "flat_native_mod.h"
#include "flat_dblm_runtime.h"
#include "flat_native_util.h"
#include "flat_number.h"

#include <stdio.h>
#include <string.h>

static int dblm_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason && reason != ctx->panic_detail)
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static uint64_t dblm_task_id(const FlatNativeCtx *ctx) {
    return ctx && ctx->task_bridge ? ctx->task_bridge->task_id : 0;
}

static int dblm_lmdb_fail(FlatNativeCtx *ctx, const char *fallback, int code) {
    if (ctx && ctx->external_error && code)
        (void)flat_external_error_set(ctx->external_error, "lmdb", ctx->panic_detail,
                                      1, code, 0, 0);
    return dblm_fail(ctx, ctx && ctx->panic_detail[0] ? ctx->panic_detail : fallback);
}

static int dblm_split_args(const char *src, char *buf, size_t buf_sz,
                           char **args, int max_args, int *out_count) {
    size_t n;
    char *p, *start;
    int depth = 0, quote = 0, escape = 0, count = 0;
    if (!src || !buf || !buf_sz || !args || !out_count) return -1;
    n = strlen(src);
    if (n >= buf_sz) return -1;
    memcpy(buf, src, n + 1);
    start = buf;
    for (p = buf;; ++p) {
        char ch = *p;
        if (quote) {
            if (escape) escape = 0;
            else if (ch == '\\') escape = 1;
            else if (ch == quote) quote = 0;
        } else if (ch == '\'' || ch == '"') quote = ch;
        else if (ch == '(' || ch == '[' || ch == '{') depth++;
        else if (ch == ')' || ch == ']' || ch == '}') { if (--depth < 0) return -1; }
        else if ((ch == ',' && depth == 0) || ch == '\0') {
            char *part;
            if (quote || depth != 0 || count >= max_args) return -1;
            if (ch) *p = '\0';
            part = flat_native_trim(start);
            if (!part[0]) return -1;
            args[count++] = part;
            if (!ch) break;
            start = p + 1;
        }
        if (!ch) break;
    }
    *out_count = count;
    return 0;
}

static int dblm_parse_id(FlatNativeCtx *ctx, const char *expr, uint32_t *out) {
    FlatValue v;
    double n;
    if (!ctx || !expr || !out || flat_native_parse_expr(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER)
        return -1;
    n = flat_number_as_f64(&v);
    if (n < 1 || n > 4294967295.0 || n != (double)(uint32_t)n) return -1;
    *out = (uint32_t)n;
    return 0;
}

static int dblm_value_view(FlatNativeCtx *ctx, const FlatValue *v,
                           const void **out_data, size_t *out_len) {
    if (!ctx || !v || !out_data || !out_len) return -1;
    if (v->tag == VAL_STR_INLINE) {
        *out_data = v->u.ins.bytes;
        *out_len = v->u.ins.len;
        return 0;
    }
    if (v->tag == VAL_STR_REF) {
        const uint8_t *p = flat_pool_read(ctx->pool, v->u.ref_id, out_len);
        if (!p) return -1;
        *out_data = p;
        return 0;
    }
    return -1;
}

static int dblm_parse_key(FlatNativeCtx *ctx, const char *expr,
                          FlatValue *value, const void **data, size_t *len) {
    if (flat_native_parse_expr(ctx, expr, value) != 0 ||
        dblm_value_view(ctx, value, data, len) != 0 || *len == 0) return -1;
    return 0;
}

static void dblm_record_lmdb_error(FlatNativeCtx *ctx, int code) {
    if (ctx && ctx->external_error && code)
        (void)flat_external_error_set(ctx->external_error, "lmdb", ctx->panic_detail,
                                      1, code, 0, 0);
}

int flat_native_dblm_open(FlatNativeCtx *ctx) {
    char buf[2048], path[FLAT_DBLM_PATH_MAX], *args[1];
    int count, code = 0;
    FlatValue value;
    const void *bytes;
    size_t len;
    uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        flat_native_parse_expr(ctx, args[0], &value) != 0 ||
        dblm_value_view(ctx, &value, &bytes, &len) != 0 || !len || len >= sizeof path ||
        memchr(bytes, 0, len) != NULL)
        return dblm_fail(ctx, "dblm.open.args");
    memcpy(path, bytes, len); path[len] = '\0';
    ctx->panic_detail[0] = 0;
    if (flat_dblm_open(ctx->dblm, path, &id, ctx->panic_detail,
                       sizeof ctx->panic_detail, &code) != 0) {
        dblm_record_lmdb_error(ctx, code);
        return dblm_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dblm.open.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_dblm_close(FlatNativeCtx *ctx) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &id) != 0) return dblm_fail(ctx, "dblm.close.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_close(ctx->dblm, id, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.close.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_begin(FlatNativeCtx *ctx) {
    char buf[512], *args[2];
    int count, code = 0, readonly = 0;
    uint32_t db_id, tx_id;
    FlatValue mode_value;
    const void *mode_bytes;
    size_t mode_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        (count != 1 && count != 2) || dblm_parse_id(ctx, args[0], &db_id) != 0)
        return dblm_fail(ctx, "dblm.begin.args");
    if (count == 2) {
        if (flat_native_parse_expr(ctx, args[1], &mode_value) != 0 ||
            dblm_value_view(ctx, &mode_value, &mode_bytes, &mode_len) != 0)
            return dblm_fail(ctx, "dblm.begin.mode");
        if (mode_len == 4 && memcmp(mode_bytes, "read", 4) == 0) readonly = 1;
        else if (!(mode_len == 5 && memcmp(mode_bytes, "write", 5) == 0))
            return dblm_fail(ctx, "dblm.begin.mode");
    }
    ctx->panic_detail[0] = 0;
    if (flat_dblm_begin(ctx->dblm, db_id, readonly, dblm_task_id(ctx), &tx_id,
                        ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.begin.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)tx_id);
}

int flat_native_dblm_set(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int count, code = 0;
    uint32_t id;
    FlatValue key_value, data_value;
    const void *key, *data;
    size_t key_len, data_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        flat_native_parse_expr(ctx, args[2], &data_value) != 0 ||
        dblm_value_view(ctx, &data_value, &data, &data_len) != 0)
        return dblm_fail(ctx, "dblm.set.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_set(ctx->dblm, id, dblm_task_id(ctx), key, key_len, data, data_len,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.set.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dblm_parse_db_key(FlatNativeCtx *ctx, char *buf, char **args,
                             uint32_t *id, FlatValue *key_value,
                             const void **key, size_t *key_len) {
    int count;
    if (dblm_split_args(ctx->inner, buf, 4096, args, 2, &count) != 0 || count != 2 ||
        dblm_parse_id(ctx, args[0], id) != 0 ||
        dblm_parse_key(ctx, args[1], key_value, key, key_len) != 0) return -1;
    return 0;
}

int flat_native_dblm_get(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.get.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_get(ctx->dblm, id, dblm_task_id(ctx), key, key_len, ctx->out, ctx->pool, &found,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.get.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dblm_has(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.has.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_has(ctx->dblm, id, dblm_task_id(ctx), key, key_len, &found,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.has.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, found);
}

int flat_native_dblm_del(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int deleted = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.del.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_del(ctx->dblm, id, dblm_task_id(ctx), key, key_len, &deleted,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.del.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, deleted);
}

static int dblm_parse_single_id(FlatNativeCtx *ctx, uint32_t *id, const char *operation) {
    char buf[128], *args[1];
    int count;
    if (!ctx || !ctx->inner || dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 ||
        count != 1 || dblm_parse_id(ctx, args[0], id) != 0) {
        char reason[64]; snprintf(reason, sizeof reason, "dblm.%s.args", operation);
        return dblm_fail(ctx, reason);
    }
    return 0;
}

int flat_native_dblm_commit(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "commit") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_commit(ctx->dblm, id, dblm_task_id(ctx), ctx->panic_detail,
                         sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.commit.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_abort(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "abort") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_abort(ctx->dblm, id, dblm_task_id(ctx), ctx->panic_detail,
                        sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.abort.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_sync(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "sync") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_sync(ctx->dblm, id, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.sync.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_count(FlatNativeCtx *ctx) {
    uint32_t id; uint64_t count = 0; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "count") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_count(ctx->dblm, id, dblm_task_id(ctx), &count, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.count.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)count);
}


int flat_native_dblm_cursor(FlatNativeCtx *ctx) {
    char buf[256], *args[1];
    int count, code = 0;
    uint32_t source_id, cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &source_id) != 0) return dblm_fail(ctx, "dblm.cursor.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_open(ctx->dblm, source_id, dblm_task_id(ctx), &cursor_id,
                              ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)cursor_id);
}

int flat_native_dblm_cursor_close(FlatNativeCtx *ctx) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &cursor_id) != 0) return dblm_fail(ctx, "dblm.cursorClose.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_close(ctx->dblm, cursor_id, dblm_task_id(ctx),
                               ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursorClose.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dblm_native_cursor_move(FlatNativeCtx *ctx, int operation, int with_key) {
    char buf[4096], *args[2];
    int count, code = 0, found = 0;
    uint32_t cursor_id;
    FlatValue key_value;
    const void *key = NULL;
    size_t key_len = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        count != (with_key ? 2 : 1) || dblm_parse_id(ctx, args[0], &cursor_id) != 0 ||
        (with_key && dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0))
        return dblm_fail(ctx, "dblm.cursor.move.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_move(ctx->dblm, cursor_id, dblm_task_id(ctx), operation,
                              key, key_len, &found, ctx->panic_detail,
                              sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.move.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, found);
}

int flat_native_dblm_first(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 0, 0); }
int flat_native_dblm_last(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 1, 0); }
int flat_native_dblm_next(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 2, 0); }
int flat_native_dblm_prev(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 3, 0); }
int flat_native_dblm_seek(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 4, 1); }

static int dblm_native_cursor_get(FlatNativeCtx *ctx, int want_key) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &cursor_id) != 0)
        return dblm_fail(ctx, "dblm.cursor.value.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_value(ctx->dblm, cursor_id, dblm_task_id(ctx), want_key,
                               ctx->out, ctx->pool, ctx->panic_detail,
                               sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.value.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dblm_cursor_key(FlatNativeCtx *ctx) { return dblm_native_cursor_get(ctx, 1); }
int flat_native_dblm_cursor_value(FlatNativeCtx *ctx) { return dblm_native_cursor_get(ctx, 0); }
