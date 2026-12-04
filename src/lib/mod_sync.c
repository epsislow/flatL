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

static void sync_free_rl_keys(FlatSyncKey *keys, size_t count) {
    size_t i;
    if (!keys) return;
    for (i = 0; i < count; ++i) free((void *)keys[i].string);
    free(keys);
}

static int sync_parse_rl_args(FlatNativeCtx *ctx, uint64_t *lock_id,
                              char name_space[SYNC_RL_NAMESPACE_MAX + 1],
                              FlatSyncKey **out_keys, size_t *out_count,
                              const char **out_panic) {
    char *copy = NULL, *id_expr, *ns_expr, *keys_expr;
    FlatValue ns_value, list_value;
    const char *ns_bytes = NULL;
    size_t ns_length = 0, i, j;
    FlatValue *items = NULL;
    FlatSyncKey *keys = NULL;
    int count = 0;
    int rc = -1;
    const char *panic_reason = "sync.rl.keys.invalid";
    if (out_panic) *out_panic = panic_reason;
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
        panic_reason = "sync.rl.handle.invalid";
        if (flat_native_parse_expr(ctx, id_expr, &id_value) != 0 || id_value.tag != VAL_NUMBER)
            goto done;
        number = flat_number_as_f64(&id_value);
        if (!(number >= 1.0) || number > 9007199254740991.0 ||
            number != (double)(uint64_t)number) goto done;
        *lock_id = (uint64_t)number;
    }
    panic_reason = "sync.rl.namespace.invalid";
    if (flat_native_parse_expr(ctx, ns_expr, &ns_value) != 0 ||
        sync_value_string(ctx, &ns_value, &ns_bytes, &ns_length) != 0 ||
        ns_length == 0 || ns_length > SYNC_RL_NAMESPACE_MAX ||
        memchr(ns_bytes, '\0', ns_length) != NULL) goto done;
    memcpy(name_space, ns_bytes, ns_length);
    name_space[ns_length] = '\0';
    panic_reason = "sync.rl.keys.invalid";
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
        panic_reason = "sync.rl.key.invalid";
        if (items[i].tag == VAL_NUMBER) {
            double value = flat_number_as_f64(&items[i]);
            if (!isfinite(value)) goto done;
            keys[i].type = 1;
            keys[i].number = value;
        } else if (items[i].tag == VAL_STR_INLINE || items[i].tag == VAL_STR_REF) {
            if (sync_value_string(ctx, &items[i], &bytes, &length) != 0 ||
                length == 0 || length > SYNC_RL_KEY_MAX || memchr(bytes, '\0', length)) goto done;
            {
                char *owned = (char *)malloc(length + 1);
                if (!owned) goto done;
                memcpy(owned, bytes, length);
                owned[length] = '\0';
                keys[i].type = 2;
                keys[i].string = owned;
                keys[i].string_length = length;
            }
        } else goto done;
        for (j = 0; j < i; ++j) {
            int duplicate = 0;
            if (keys[i].type != keys[j].type) continue;
            if (keys[i].type == 1) duplicate = keys[i].number == keys[j].number;
            else duplicate = keys[i].string_length == keys[j].string_length &&
                             memcmp(keys[i].string, keys[j].string, keys[i].string_length) == 0;
            if (duplicate) { panic_reason = "sync.rl.key.duplicate"; goto done; }
        }
    }
    *out_keys = keys;
    *out_count = (size_t)count;
    keys = NULL;
    rc = 0;
done:
    if (out_panic) *out_panic = panic_reason;
    free(copy);
    free(items);
    if (rc != 0) sync_free_rl_keys(keys, (size_t)(count > 0 ? count : 0));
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
    const char *parse_panic = "sync.rl.keys.invalid";
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) || !callback)
        return sync_fail(ctx, "sync.rl.context.invalid");
    if (sync_parse_rl_args(ctx, &lock_id, name_space, &keys, &count, &parse_panic) != 0)
        return sync_fail(ctx, parse_panic);
    rc = callback(ctx->task_bridge->user, ctx->task_bridge->task_id, lock_id,
                  name_space, keys, count);
    sync_free_rl_keys(keys, count);
    if (rc < 0) {
        const char *reason = NULL;
        switch (rc) {
        case -2: reason = "sync.rl.handle.invalid"; break;
        case -3: reason = "sync.rl.keys.invalid"; break;
        case -4: reason = "sync.rl.lock.recursive"; break;
        case -5: reason = "sync.rl.unlock.not-owner"; break;
        case -6: reason = "sync.rl.close.busy"; break;
        case -7: reason = "sync.rl.deadlock"; break;
        case -8: reason = "sync.rl.wait.channel-transaction"; break;
        case -9: reason = "sync.rl.close.not-owner"; break;
        default: break;
        }
        if (reason) return sync_fail(ctx, reason);
        { char fallback[64]; snprintf(fallback, sizeof fallback, "%s.failed", operation);
          return sync_fail(ctx, fallback); }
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
    uint64_t id;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_rl_close || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.rl.handle.invalid");
    rc = ctx->task_bridge->sync_rl_close(ctx->task_bridge->user, ctx->task_bridge->task_id, id);
    if (rc == -2) return sync_fail(ctx, "sync.rl.handle.invalid");
    if (rc == -6) return sync_fail(ctx, "sync.rl.close.busy");
    if (rc == -9) return sync_fail(ctx, "sync.rl.close.not-owner");
    if (rc == -10) return sync_fail(ctx, "sync.rl.close.referenced");
    if (rc != 0) return sync_fail(ctx, "sync.rlClose.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}


/* Public Read/Write Lock API. Blocking operations cooperate with the task
 * scheduler through the same retry/yield contract as the other sync locks. */
static int sync_rw_id_call(FlatNativeCtx *ctx,
                           int (*callback)(void *, uint64_t, uint64_t),
                           const char *operation, int try_only, int unlock) {
    uint64_t id;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !callback || sync_parse_id(ctx, &id) != 0) {
        char reason[80];
        snprintf(reason, sizeof reason, "sync.%s.args", operation);
        return sync_fail(ctx, reason);
    }
    rc = callback(ctx->task_bridge->user, ctx->task_bridge->task_id, id);
    if (rc < 0) {
        const char *reason = NULL;
        switch (rc) {
        case -2: reason = "sync.rw.handle.invalid"; break;
        case -3: reason = "sync.rw.lock.recursive"; break;
        case -4: reason = "sync.rw.unlock.not-owner"; break;
        case -5: reason = "sync.rw.close.busy"; break;
        case -6: reason = "sync.rw.deadlock"; break;
        case -7: reason = "sync.rw.wait.channel-transaction"; break;
        case -8: reason = "sync.rw.poisoned"; break;
        case -9: reason = "sync.rw.recover.busy"; break;
        default: break;
        }
        if (reason) return sync_fail(ctx, reason);
        { char fallback[80]; snprintf(fallback, sizeof fallback, "sync.%s.failed", operation);
          return sync_fail(ctx, fallback); }
    }
    if (!try_only && !unlock && rc == 2) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc == 0);
}

int flat_native_sync_rw_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || ctx->inner[0] ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_rw_create)
        return sync_fail(ctx, "sync.rwCreate.context");
    if (ctx->task_bridge->sync_rw_create(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, &id) != 0 || !id)
        return sync_fail(ctx, "sync.rwCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_rw_read_lock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_read_lock : NULL,
                           "rwReadLock", 0, 0);
}
int flat_native_sync_rw_try_read_lock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_try_read_lock : NULL,
                           "rwTryReadLock", 1, 0);
}
int flat_native_sync_rw_read_unlock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_read_unlock : NULL,
                           "rwReadUnlock", 1, 1);
}
int flat_native_sync_rw_write_lock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_write_lock : NULL,
                           "rwWriteLock", 0, 0);
}
int flat_native_sync_rw_try_write_lock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_try_write_lock : NULL,
                           "rwTryWriteLock", 1, 0);
}
int flat_native_sync_rw_write_unlock(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_write_unlock : NULL,
                           "rwWriteUnlock", 1, 1);
}

int flat_native_sync_rw_state(FlatNativeCtx *ctx) {
    static const char *const states[] = {"UNLOCKED", "READERS", "WRITER", "POISONED", "RECOVERING"};
    uint64_t id;
    int state = -1, state_rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_rw_state || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.rwState.args");
    state_rc = ctx->task_bridge->sync_rw_state(ctx->task_bridge->user,
                                                ctx->task_bridge->task_id, id, &state);
    if (state_rc != 0) {
        if (state_rc == -2) return sync_fail(ctx, "sync.rw.handle.invalid");
        return sync_fail(ctx, "sync.rwState.failed");
    }
    if (state < 0 || state >= (int)(sizeof states / sizeof states[0]))
        return sync_fail(ctx, "sync.rwState.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_str_inline(ctx->out, states[state], strlen(states[state]));
}

int flat_native_sync_rw_recover(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_recover : NULL,
                           "rwRecover", 1, 1);
}
int flat_native_sync_rw_close(FlatNativeCtx *ctx) {
    return sync_rw_id_call(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rw_close : NULL,
                           "rwClose", 1, 1);
}


static int sync_parse_rl_probe_args(FlatNativeCtx *ctx, uint64_t *lock_id,
                                    char name_space[SYNC_RL_NAMESPACE_MAX + 1],
                                    FlatSyncKey *key, const char **out_panic) {
    char *copy = NULL, *id_expr, *ns_expr, *key_expr;
    FlatValue value;
    const char *bytes = NULL;
    size_t length = 0;
    int rc = -1;
    const char *panic_reason = "sync.rl.key.invalid";
    if (out_panic) *out_panic = panic_reason;
    if (!ctx || !ctx->inner || !lock_id || !name_space || !key || !ctx->pool) return -1;
    copy = (char *)malloc(strlen(ctx->inner) + 1);
    if (!copy) return -1;
    strcpy(copy, ctx->inner);
    if (sync_split_three(copy, &id_expr, &ns_expr, &key_expr) != 0) goto done;
    panic_reason = "sync.rl.handle.invalid";
    if (flat_native_parse_expr(ctx, id_expr, &value) != 0 || value.tag != VAL_NUMBER) goto done;
    {
        double n = flat_number_as_f64(&value);
        if (!(n >= 1.0) || n > 9007199254740991.0 || n != (double)(uint64_t)n) goto done;
        *lock_id = (uint64_t)n;
    }
    panic_reason = "sync.rl.namespace.invalid";
    if (flat_native_parse_expr(ctx, ns_expr, &value) != 0 ||
        sync_value_string(ctx, &value, &bytes, &length) != 0 || !length ||
        length > SYNC_RL_NAMESPACE_MAX || memchr(bytes, '\0', length)) goto done;
    memcpy(name_space, bytes, length); name_space[length] = '\0';
    panic_reason = "sync.rl.key.invalid";
    if (flat_native_parse_expr(ctx, key_expr, &value) != 0) goto done;
    memset(key, 0, sizeof *key);
    if (value.tag == VAL_NUMBER) {
        key->type = 1; key->number = flat_number_as_f64(&value);
        if (!isfinite(key->number)) goto done;
    } else if (value.tag == VAL_STR_INLINE || value.tag == VAL_STR_REF) {
        if (sync_value_string(ctx, &value, &bytes, &length) != 0 || !length ||
            length > SYNC_RL_KEY_MAX || memchr(bytes, '\0', length)) goto done;
        key->type = 2; key->string = bytes; key->string_length = length;
    } else goto done;
    rc = 0;
done:
    if (out_panic) *out_panic = panic_reason;
    free(copy);
    return rc;
}

static int sync_rl_probe(FlatNativeCtx *ctx,
                         int (*callback)(void *, uint64_t, uint64_t, const char *,
                                         const FlatSyncKey *, int *)) {
    uint64_t lock_id;
    char name_space[SYNC_RL_NAMESPACE_MAX + 1];
    FlatSyncKey key;
    int locked = 0, rc;
    const char *parse_panic = "sync.rl.key.invalid";
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) || !callback)
        return sync_fail(ctx, "sync.rl.context.invalid");
    if (sync_parse_rl_probe_args(ctx, &lock_id, name_space, &key, &parse_panic) != 0)
        return sync_fail(ctx, parse_panic);
    rc = callback(ctx->task_bridge->user, ctx->task_bridge->task_id, lock_id,
                  name_space, &key, &locked);
    if (rc == -2) return sync_fail(ctx, "sync.rl.handle.invalid");
    if (rc == -3) return sync_fail(ctx, "sync.rl.key.invalid");
    if (rc != 0) return sync_fail(ctx, "sync.rl.probe.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, locked != 0);
}

int flat_native_sync_rl_is_locked(FlatNativeCtx *ctx) {
    return sync_rl_probe(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_is_locked : NULL);
}

int flat_native_sync_rl_has_lock(FlatNativeCtx *ctx) {
    return sync_rl_probe(ctx, ctx && ctx->task_bridge ? ctx->task_bridge->sync_rl_has_lock : NULL);
}


#define SYNC_WG_TASKS_MAX 4096

static int sync_split_two(char *inner, char **a, char **b) {
    int depth = 0;
    char *p;
    if (!inner || !a || !b) return -1;
    for (p = inner; *p; ++p) {
        if (*p == '[' || *p == '(' || *p == '{') depth++;
        else if (*p == ']' || *p == ')' || *p == '}') { if (depth > 0) depth--; }
        else if (*p == ',' && depth == 0) {
            *p = '\0'; *a = flat_native_trim(inner); *b = flat_native_trim(p + 1);
            return (**a && **b) ? 0 : -1;
        }
    }
    return -1;
}

static int sync_parse_id_expr(FlatNativeCtx *ctx, const char *expr, uint64_t *out_id) {
    FlatNativeCtx copy;
    if (!ctx || !expr) return -1;
    copy = *ctx; copy.inner = (char *)expr;
    return sync_parse_id(&copy, out_id);
}

int flat_native_sync_wg_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || ctx->inner[0] ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_wg_create)
        return sync_fail(ctx, "sync.wgCreate.context");
    if (ctx->task_bridge->sync_wg_create(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, &id) != 0 || !id)
        return sync_fail(ctx, "sync.wgCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_wg_add(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *list_expr;
    FlatValue list_value, item;
    uint64_t group_id = 0, *task_ids = NULL;
    int count = 0, i, rc;
    size_t j;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_wg_add)
        return sync_fail(ctx, "sync.wgAdd.context");
    copy = (char *)malloc(strlen(ctx->inner) + 1);
    if (!copy) return sync_fail(ctx, "sync.wgAdd.memory");
    strcpy(copy, ctx->inner);
    if (sync_split_two(copy, &id_expr, &list_expr) != 0) {
        free(copy); return sync_fail(ctx, "sync.wgAdd.args");
    }
    if (sync_parse_id_expr(ctx, id_expr, &group_id) != 0) {
        free(copy); return sync_fail(ctx, "sync.wg.handle.invalid");
    }
    if (flat_native_parse_expr(ctx, list_expr, &list_value) != 0 ||
        list_value.tag != VAL_LIST ||
        flat_list_len(ctx->coll, list_value.u.coll_id, &count) != 0 ||
        count <= 0 || count > SYNC_WG_TASKS_MAX) {
        free(copy); return sync_fail(ctx, "sync.wg.tasks.invalid");
    }
    task_ids = (uint64_t *)calloc((size_t)count, sizeof *task_ids);
    if (!task_ids) { free(copy); return sync_fail(ctx, "sync.wgAdd.memory"); }
    for (i = 0; i < count; ++i) {
        double number;
        if (flat_list_get(ctx->coll, list_value.u.coll_id, i, &item) != 0 ||
            item.tag != VAL_NUMBER) {
            free(task_ids); free(copy); return sync_fail(ctx, "sync.wg.task.invalid");
        }
        number = flat_number_as_f64(&item);
        if (!(number >= 1.0) || number > 9007199254740991.0 ||
            number != (double)(uint64_t)number) {
            free(task_ids); free(copy); return sync_fail(ctx, "sync.wg.task.invalid");
        }
        task_ids[i] = (uint64_t)number;
        for (j = 0; j < (size_t)i; ++j) if (task_ids[j] == task_ids[i]) {
            free(task_ids); free(copy); return sync_fail(ctx, "sync.wg.task.duplicate");
        }
    }
    rc = ctx->task_bridge->sync_wg_add(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                      group_id, task_ids, (size_t)count);
    free(task_ids); free(copy);
    if (rc < 0) {
        switch (rc) {
        case -2: return sync_fail(ctx, "sync.wg.handle.invalid");
        case -3: return sync_fail(ctx, "sync.wg.task.invalid");
        case -4: return sync_fail(ctx, "sync.wg.task.duplicate");
        case -5: return sync_fail(ctx, "sync.wg.add.closed");
        default: return sync_fail(ctx, "sync.wgAdd.failed");
        }
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_wg_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_wg_close || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.wgClose.args");
    rc = ctx->task_bridge->sync_wg_close(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, id);
    if (rc == -2) return sync_fail(ctx, "sync.wg.handle.invalid");
    if (rc == -3) return sync_fail(ctx, "sync.wg.close.already-closed");
    if (rc != 0) return sync_fail(ctx, "sync.wgClose.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_wg_wait(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    FlatSyncWaitGroupResult result;
    FlatValue values[5];
    char keys[5][FLAT_OBJ_KEY_MAX + 1] = {
        "total", "completed", "failed", "cancelled", "panicked"
    };
    uint32_t object_id = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_wg_wait || !ctx->pool || !ctx->coll ||
        sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.wgWait.args");
    memset(&result, 0, sizeof result);
    rc = ctx->task_bridge->sync_wg_wait(ctx->task_bridge->user,
                                        ctx->task_bridge->task_id, id, &result);
    if (rc < 0) {
        switch (rc) {
        case -2: return sync_fail(ctx, "sync.wg.handle.invalid");
        case -3: return sync_fail(ctx, "sync.wg.wait.not-closed");
        case -4: return sync_fail(ctx, "sync.wg.wait.self");
        case -5: return sync_fail(ctx, "sync.wg.deadlock");
        case -6: return sync_fail(ctx, "sync.wg.wait.channel-transaction");
        default: return sync_fail(ctx, "sync.wgWait.failed");
        }
    }
    if (rc == 1) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_bool(ctx->out, 0);
    }
    flat_value_set_number(&values[0], (double)result.total);
    flat_value_set_number(&values[1], (double)result.completed);
    flat_value_set_number(&values[2], (double)result.failed);
    flat_value_set_number(&values[3], (double)result.cancelled);
    flat_value_set_number(&values[4], (double)result.panicked);
    if (flat_obj_build(ctx->coll, ctx->pool,
                       (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 5,
                       &object_id) != 0 || flat_value_set_object(ctx->out, object_id) != 0)
        return sync_fail(ctx, "sync.wgWait.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}


#define SYNC_BR_TASKS_MAX 4096

int flat_native_sync_br_create(FlatNativeCtx *ctx) {
    FlatValue list_value, item;
    uint64_t *task_ids = NULL, barrier_id = 0;
    int count = 0, i, rc;
    size_t j;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->coll ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_br_create)
        return sync_fail(ctx, "sync.brCreate.context");
    if (flat_native_parse_expr(ctx, ctx->inner, &list_value) != 0 ||
        list_value.tag != VAL_LIST ||
        flat_list_len(ctx->coll, list_value.u.coll_id, &count) != 0 ||
        count <= 0 || count > SYNC_BR_TASKS_MAX)
        return sync_fail(ctx, "sync.br.participants.invalid");
    task_ids = (uint64_t *)calloc((size_t)count, sizeof(*task_ids));
    if (!task_ids) return sync_fail(ctx, "sync.brCreate.memory");
    for (i = 0; i < count; ++i) {
        double number;
        if (flat_list_get(ctx->coll, list_value.u.coll_id, i, &item) != 0 ||
            item.tag != VAL_NUMBER) {
            free(task_ids); return sync_fail(ctx, "sync.br.participant.invalid");
        }
        number = flat_number_as_f64(&item);
        if (!(number >= 1.0) || number > 9007199254740991.0 ||
            number != (double)(uint64_t)number) {
            free(task_ids); return sync_fail(ctx, "sync.br.participant.invalid");
        }
        task_ids[i] = (uint64_t)number;
        for (j = 0; j < (size_t)i; ++j) if (task_ids[j] == task_ids[i]) {
            free(task_ids); return sync_fail(ctx, "sync.br.participant.duplicate");
        }
    }
    rc = ctx->task_bridge->sync_br_create(ctx->task_bridge->user,
        ctx->task_bridge->task_id, task_ids, (size_t)count, &barrier_id);
    free(task_ids);
    if (rc < 0 || !barrier_id) {
        if (rc == -3) return sync_fail(ctx, "sync.br.participant.invalid");
        if (rc == -4) return sync_fail(ctx, "sync.brCreate.memory");
        return sync_fail(ctx, "sync.brCreate.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)barrier_id);
}

int flat_native_sync_br_wait(FlatNativeCtx *ctx) {
    uint64_t barrier_id = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_br_wait ||
        sync_parse_id(ctx, &barrier_id) != 0)
        return sync_fail(ctx, "sync.brWait.args");
    rc = ctx->task_bridge->sync_br_wait(ctx->task_bridge->user,
        ctx->task_bridge->task_id, barrier_id);
    if (rc < 0) {
        switch (rc) {
        case -2: return sync_fail(ctx, "sync.br.handle.invalid");
        case -3: return sync_fail(ctx, "sync.br.not-participant");
        case -5: return sync_fail(ctx, "sync.br.deadlock");
        default: return sync_fail(ctx, "sync.brWait.failed");
        }
    }
    if (rc == 1) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_bool(ctx->out, 0);
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc == 0);
}

int flat_native_sync_br_gen(FlatNativeCtx *ctx) {
    uint64_t id = 0, generation = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_br_gen || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.brGen.args");
    rc = ctx->task_bridge->sync_br_gen(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                       id, &generation);
    if (rc != 0) return sync_fail(ctx, rc == -2 ? "sync.br.handle.invalid" : "sync.brGen.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)generation);
}

int flat_native_sync_br_state(FlatNativeCtx *ctx) {
    static const char *const states[] = {"ACTIVE", "BROKEN"};
    uint64_t id = 0;
    int state = -1, rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_br_state || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.brState.args");
    rc = ctx->task_bridge->sync_br_state(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                         id, &state);
    if (rc != 0) return sync_fail(ctx, rc == -2 ? "sync.br.handle.invalid" : "sync.brState.failed");
    if (state < 0 || state >= (int)(sizeof states / sizeof states[0]))
        return sync_fail(ctx, "sync.brState.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_str_inline(ctx->out, states[state], strlen(states[state]));
}

int flat_native_sync_br_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_br_close || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.brClose.args");
    rc = ctx->task_bridge->sync_br_close(ctx->task_bridge->user, ctx->task_bridge->task_id, id);
    if (rc != 0) {
        if (rc == -2) return sync_fail(ctx, "sync.br.handle.invalid");
        if (rc == -3) return sync_fail(ctx, "sync.br.close-busy");
        return sync_fail(ctx, "sync.brClose.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_oc_create(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || ctx->inner[0] ||
        !sync_require_bridge(ctx) || !ctx->task_bridge->sync_oc_create)
        return sync_fail(ctx, "sync.ocCreate.context");
    if (ctx->task_bridge->sync_oc_create(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, &id) != 0 || id == 0)
        return sync_fail(ctx, "sync.ocCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_oc_run(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *block_expr;
    uint64_t id = 0;
    uint32_t block_id = 0;
    size_t i;
    int rc = -1, found = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->inner || !ctx->bc ||
        !ctx->bc->block_labels || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_oc_enter || !ctx->task_bridge->sync_oc_complete)
        return sync_fail(ctx, "sync.ocRun.context");
    copy = (char *)malloc(strlen(ctx->inner) + 1);
    if (!copy) return sync_fail(ctx, "sync.ocRun.memory");
    strcpy(copy, ctx->inner);
    if (sync_split_two(copy, &id_expr, &block_expr) != 0 ||
        sync_parse_id_expr(ctx, id_expr, &id) != 0 || block_expr[0] != '#' ||
        block_expr[1] == '\0' || strpbrk(block_expr, " \t\r\n")) {
        free(copy);
        return sync_fail(ctx, "sync.ocRun.args");
    }
    for (i = 0; i < ctx->bc->block_count; ++i) {
        if (strcmp(ctx->bc->block_labels[i], block_expr) == 0) {
            block_id = ctx->bc->blocks[i].block_id;
            found = 1;
            break;
        }
    }
    free(copy);
    if (!found) return sync_fail(ctx, "sync.ocRun.block.invalid");
    rc = ctx->task_bridge->sync_oc_enter(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, id);
    if (rc < 0) {
        if (rc == -2) return sync_fail(ctx, "sync.oc.handle.invalid");
        if (rc == -3) return sync_fail(ctx, "sync.oc.run.recursive");
        if (rc == -4) return sync_fail(ctx, "sync.oc.closed");
        if (rc == -5) return sync_fail(ctx, "sync.oc.channel-transaction");
        if (rc == -6) return sync_fail(ctx, "sync.oc.deadlock");
        return sync_fail(ctx, "sync.ocRun.failed");
    }
    if (rc == 2) {
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    } else if (rc == 1) {
        ctx->task_bridge->call_block_requested = 1;
        ctx->task_bridge->call_block_id = block_id;
        ctx->task_bridge->call_block_token = id;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_oc_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_oc_close || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.ocClose.args");
    rc = ctx->task_bridge->sync_oc_close(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, id);
    if (rc == -2) return sync_fail(ctx, "sync.oc.handle.invalid");
    if (rc == -3) return sync_fail(ctx, "sync.oc.close.running");
    if (rc == -4) return sync_fail(ctx, "sync.oc.close.waiters");
    if (rc != 0) return sync_fail(ctx, "sync.ocClose.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}


/* Atomic values intentionally use one portable signed-64-bit integer domain.
 * Decimal/floating values and unsigned values above INT64_MAX are rejected. */
static int sync_parse_i64_expr(FlatNativeCtx *ctx, const char *expr, int64_t *out) {
    FlatNativeCtx copy;
    FlatValue value;
    FlatNumStor stor;
    if (!ctx || !expr || !out) return -1;
    copy = *ctx;
    copy.inner = (char *)expr;
    if (flat_native_parse_expr(&copy, copy.inner, &value) != 0 ||
        value.tag != VAL_NUMBER || flat_number_class(&value) != FLAT_NUM_CLASS_WHOLE)
        return -1;
    stor = flat_number_stor(&value);
    switch (stor) {
    case FLAT_NUM_STOR_S8: case FLAT_NUM_STOR_S16:
    case FLAT_NUM_STOR_S32: case FLAT_NUM_STOR_S64:
        *out = value.u.number.payload.i64;
        return 0;
    case FLAT_NUM_STOR_U8: case FLAT_NUM_STOR_U16: case FLAT_NUM_STOR_U32:
        *out = (int64_t)value.u.number.payload.u64;
        return 0;
    case FLAT_NUM_STOR_U64:
        if (value.u.number.payload.u64 > (uint64_t)INT64_MAX) return -1;
        *out = (int64_t)value.u.number.payload.u64;
        return 0;
    default:
        return -1;
    }
}

static int sync_at_parse_id_value(FlatNativeCtx *ctx, const char *id_expr,
                                  const char *value_expr, uint64_t *id, int64_t *value) {
    return sync_parse_id_expr(ctx, id_expr, id) == 0 &&
           sync_parse_i64_expr(ctx, value_expr, value) == 0 ? 0 : -1;
}

int flat_native_sync_at_create(FlatNativeCtx *ctx) {
    int64_t initial;
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_create || sync_parse_i64_expr(ctx, ctx->inner, &initial) != 0)
        return sync_fail(ctx, "sync.atCreate.args");
    if (ctx->task_bridge->sync_at_create(ctx->task_bridge->user,
            ctx->task_bridge->task_id, initial, &id) != 0 || !id)
        return sync_fail(ctx, "sync.atCreate.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_sync_at_load(FlatNativeCtx *ctx) {
    uint64_t id = 0; int64_t value = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_load || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.atLoad.args");
    if (ctx->task_bridge->sync_at_load(ctx->task_bridge->user,
            ctx->task_bridge->task_id, id, &value) != 0)
        return sync_fail(ctx, "sync.at.handle.invalid");
    flat_number_set_whole_i64(ctx->out, value);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_sync_at_store(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *value_expr; uint64_t id = 0; int64_t value = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_store || !ctx->inner) return sync_fail(ctx, "sync.atStore.args");
    copy = (char *)malloc(strlen(ctx->inner) + 1); if (!copy) return sync_fail(ctx, "sync.atStore.memory");
    strcpy(copy, ctx->inner);
    rc = sync_split_two(copy, &id_expr, &value_expr);
    if (rc != 0 || sync_at_parse_id_value(ctx, id_expr, value_expr, &id, &value) != 0) {
        free(copy); return sync_fail(ctx, "sync.atStore.args");
    }
    free(copy);
    if (ctx->task_bridge->sync_at_store(ctx->task_bridge->user,
            ctx->task_bridge->task_id, id, value) != 0) return sync_fail(ctx, "sync.at.handle.invalid");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}

int flat_native_sync_at_add(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *delta_expr; uint64_t id = 0; int64_t delta = 0, value = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_add || !ctx->inner) return sync_fail(ctx, "sync.atAdd.args");
    copy = (char *)malloc(strlen(ctx->inner) + 1); if (!copy) return sync_fail(ctx, "sync.atAdd.memory");
    strcpy(copy, ctx->inner); rc = sync_split_two(copy, &id_expr, &delta_expr);
    if (rc != 0 || sync_at_parse_id_value(ctx, id_expr, delta_expr, &id, &delta) != 0) {
        free(copy); return sync_fail(ctx, "sync.atAdd.args");
    }
    free(copy);
    rc = ctx->task_bridge->sync_at_add(ctx->task_bridge->user, ctx->task_bridge->task_id, id, delta, &value);
    if (rc == -2) return sync_fail(ctx, "sync.atAdd.overflow");
    if (rc != 0) return sync_fail(ctx, "sync.at.handle.invalid");
    flat_number_set_whole_i64(ctx->out, value); *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_sync_at_exchange(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *value_expr; uint64_t id = 0; int64_t value = 0, previous = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_exchange || !ctx->inner) return sync_fail(ctx, "sync.atExchange.args");
    copy = (char *)malloc(strlen(ctx->inner) + 1); if (!copy) return sync_fail(ctx, "sync.atExchange.memory");
    strcpy(copy, ctx->inner); rc = sync_split_two(copy, &id_expr, &value_expr);
    if (rc != 0 || sync_at_parse_id_value(ctx, id_expr, value_expr, &id, &value) != 0) {
        free(copy); return sync_fail(ctx, "sync.atExchange.args");
    }
    free(copy);
    if (ctx->task_bridge->sync_at_exchange(ctx->task_bridge->user,
            ctx->task_bridge->task_id, id, value, &previous) != 0)
        return sync_fail(ctx, "sync.at.handle.invalid");
    flat_number_set_whole_i64(ctx->out, previous); *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_sync_at_compare_exchange(FlatNativeCtx *ctx) {
    char *copy = NULL, *id_expr, *expected_expr, *desired_expr;
    uint64_t id = 0; int64_t expected = 0, desired = 0; int exchanged = 0;
    int rc;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_compare_exchange || !ctx->inner)
        return sync_fail(ctx, "sync.atCompareExchange.args");
    copy = (char *)malloc(strlen(ctx->inner) + 1);
    if (!copy) return sync_fail(ctx, "sync.atCompareExchange.memory");
    strcpy(copy, ctx->inner);
    rc = sync_split_three(copy, &id_expr, &expected_expr, &desired_expr);
    if (rc != 0 || sync_parse_id_expr(ctx, id_expr, &id) != 0 ||
        sync_parse_i64_expr(ctx, expected_expr, &expected) != 0 ||
        sync_parse_i64_expr(ctx, desired_expr, &desired) != 0) {
        free(copy); return sync_fail(ctx, "sync.atCompareExchange.args");
    }
    free(copy);
    if (ctx->task_bridge->sync_at_compare_exchange(ctx->task_bridge->user,
            ctx->task_bridge->task_id, id, expected, desired, &exchanged) != 0)
        return sync_fail(ctx, "sync.at.handle.invalid");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, exchanged);
}

int flat_native_sync_at_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !sync_require_bridge(ctx) ||
        !ctx->task_bridge->sync_at_close || sync_parse_id(ctx, &id) != 0)
        return sync_fail(ctx, "sync.atClose.args");
    if (ctx->task_bridge->sync_at_close(ctx->task_bridge->user,
            ctx->task_bridge->task_id, id) != 0)
        return sync_fail(ctx, "sync.at.handle.invalid");
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}
