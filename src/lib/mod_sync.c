#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

#define SYNC_RL_NAMESPACE_MAX 255
#define SYNC_RL_KEY_MAX 255
#define SYNC_RL_KEYS_MAX 4096

static int sync_split_three(char *inner, char **a, char **b, char **c) {
    int depth = 0;
    char *p, *first = NULL, *second = NULL;
    if (!inner || !a || !b || !c) return -1;
    for (p = inner; *p; ++p) {
        if (*p == '[' || *p == '(' || *p == '{') depth++;
        else if (*p == ']' || *p == ')' || *p == '}') { if (depth > 0) depth--; }
        else if (*p == ',' && depth == 0) {
            if (!first) { *p = '\0'; first = p; }
            else { *p = '\0'; second = p; break; }
        }
    }
    if (!first || !second) return -1;
    *a = flat_native_trim(inner);
    *b = flat_native_trim(first + 1);
    *c = flat_native_trim(second + 1);
    return 0;
}

static int sync_value_string(FlatNativeCtx *ctx, const FlatValue *value,
                             const char **bytes, size_t *length) {
    if (!ctx || !value || !bytes || !length || !ctx->pool) return -1;
    if (value->tag == VAL_STR_INLINE) {
        *bytes = value->u.ins.bytes;
        *length = value->u.ins.len;
        return 0;
    }
    if (value->tag == VAL_STR_REF) {
        *bytes = (const char *)flat_pool_read(ctx->pool, value->u.ref_id, length);
        return *bytes ? 0 : -1;
    }
    return -1;
}

static int sync_parse_rl_args(FlatNativeCtx *ctx, uint64_t *lock_id,
                              char name_space[SYNC_RL_NAMESPACE_MAX + 1],
                              FlatSyncKey **out_keys, size_t *out_count) {
    char *copy = NULL, *id_expr, *ns_expr, *keys_expr;
    FlatValue ns_value, list_value;
    const char *ns_bytes = NULL;
    size_t ns_length = 0, i, j;
    FlatValue *items = NULL;
    FlatSyncKey *keys = NULL;
    int count = 0;
    int rc = -1;
    if (!ctx || !ctx->inner || !lock_id || !name_space || !out_keys || !out_count || !ctx->coll)
        return -1;
    *out_keys = NULL;
    *out_count = 0;
    copy = (char *)malloc(strlen(ctx->inner) + 1);
    if (!copy) return -1;
    strcpy(copy, ctx->inner);
    if (sync_split_three(copy, &id_expr, &ns_expr, &keys_expr) != 0) goto done;
    {
        FlatValue id_value;
        double number;
        if (flat_native_parse_expr(ctx, id_expr, &id_value) != 0 || id_value.tag != VAL_NUMBER)
            goto done;
        number = flat_number_as_f64(&id_value);
        if (!(number >= 1.0) || number > 9007199254740991.0 ||
            number != (double)(uint64_t)number) goto done;
        *lock_id = (uint64_t)number;
    }
    if (flat_native_parse_expr(ctx, ns_expr, &ns_value) != 0 ||
        sync_value_string(ctx, &ns_value, &ns_bytes, &ns_length) != 0 ||
        ns_length == 0 || ns_length > SYNC_RL_NAMESPACE_MAX ||
        memchr(ns_bytes, '\0', ns_length) != NULL) goto done;
    memcpy(name_space, ns_bytes, ns_length);
    name_space[ns_length] = '\0';
    if (flat_native_parse_expr(ctx, keys_expr, &list_value) != 0 || list_value.tag != VAL_LIST ||
        flat_list_len(ctx->coll, list_value.u.coll_id, &count) != 0 ||
        count <= 0 || count > SYNC_RL_KEYS_MAX) goto done;
    items = (FlatValue *)calloc((size_t)count, sizeof *items);
    keys = (FlatSyncKey *)calloc((size_t)count, sizeof *keys);
    if (!items || !keys) goto done;
    for (i = 0; i < (size_t)count; ++i) {
        const char *bytes = NULL;
        size_t length = 0;
        if (flat_list_get(ctx->coll, list_value.u.coll_id, (int)i, &items[i]) != 0) goto done;
        if (items[i].tag == VAL_NUMBER) {
            double value = flat_number_as_f64(&items[i]);
            if (!isfinite(value)) goto done;
            keys[i].type = 1;
            keys[i].number = value;
        } else if (items[i].tag == VAL_STR_INLINE || items[i].tag == VAL_STR_REF) {
            if (sync_value_string(ctx, &items[i], &bytes, &length) != 0 ||
                length == 0 || length > SYNC_RL_KEY_MAX || memchr(bytes, '\0', length)) goto done;
            keys[i].type = 2;
            keys[i].string = bytes;
            keys[i].string_length = length;
        } else goto done;
        for (j = 0; j < i; ++j) {
            int duplicate = 0;
            if (keys[i].type != keys[j].type) continue;
            if (keys[i].type == 1) duplicate = keys[i].number == keys[j].number;
            else duplicate = keys[i].string_length == keys[j].string_length &&
                             memcmp(keys[i].string, keys[j].string, keys[i].string_length) == 0;
            if (duplicate) goto done;
        }
    }
    *out_keys = keys;
    *out_count = (size_t)count;
    keys = NULL;
    rc = 0;
done:
    free(copy);
    free(items);
    free(keys);
    return rc;
}

static int sync_rl_call(FlatNativeCtx *ctx,
                        int (*callback)(void *, uint64_t, uint64_t, const char *,
                                        const FlatSyncKey *, size_t),
                        const char *operation, int try_only) {
    uint64_t lock_id = 0;
    char name_space[SYNC_RL_NAMESPACE_MAX + 1];
    FlatSyncKey *keys = NULL;
    size_t count = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) || !callback ||
        sync_parse_rl_args(ctx, &lock_id, name_space, &keys, &count) != 0) {
        char reason[64];
        snprintf(reason, sizeof reason, "%s.args", operation);
        return sync_fail(ctx, reason);
    }
    rc = callback(ctx->task_bridge->user, ctx->task_bridge->task_id, lock_id,
                  name_space, keys, count);
    free(keys);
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

int flat_native_sync_rl_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || ctx->inner[0] ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_rl_create)
        return sync_fail(ctx, "sync.rlCreate.context");
    if (ctx->task_bridge->sync_rl_create(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, &id) != 0 || id == 0)
        return sync_fail(ctx, "sync.rlCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_rl_lock(FlatNativeCtx *ctx) {
    return sync_rl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_lock : NULL,
                        "sync.rlLock", 0);
}

int flat_native_sync_rl_try_lock(FlatNativeCtx *ctx) {
    return sync_rl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_try_lock : NULL,
                        "sync.rlTryLock", 1);
}

int flat_native_sync_rl_unlock(FlatNativeCtx *ctx) {
    return sync_rl_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_unlock : NULL,
                        "sync.rlUnlock", 1);
}

int flat_native_sync_rl_close(FlatNativeCtx *ctx) {
    return sync_mx_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_close : NULL,
                           "sync.rlClose");
}
