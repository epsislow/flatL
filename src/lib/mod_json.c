#include "flat_native_mod.h"
#include "flat_native_util.h"

#include <stdlib.h>
#include <string.h>

static int string_from_inner(FlatNativeCtx *ctx, char **token, size_t *token_len) {
    FlatValue src;
    const uint8_t *bytes;
    size_t len = 0;
    char *copy;

    if (!ctx || !ctx->inner || !token || !token_len ||
        flat_native_parse_expr(ctx, ctx->inner, &src) != 0) return -1;
    if (src.tag == VAL_STR_INLINE) {
        bytes = (const uint8_t *)src.u.ins.bytes;
        len = src.u.ins.len;
    } else if (src.tag == VAL_STR_REF) {
        bytes = flat_pool_read(ctx->pool, src.u.ref_id, &len);
        if (!bytes) return -1;
    } else {
        return -1;
    }
    if (len == SIZE_MAX) return -1;
    copy = malloc(len + 1);
    if (!copy) return -1;
    if (len) memcpy(copy, bytes, len);
    copy[len] = '\0';
    *token = copy;
    *token_len = len;
    return 0;
}

static int json_size_add(size_t *total, size_t amount) {
    if (amount > SIZE_MAX - *total) return -1;
    *total += amount;
    return 0;
}

/* Upper bound: every input byte in a JSON string can expand to six bytes. */
static int json_stringify_bound(const FlatValue *v, FlatStringPool *pool,
                                FlatCollectionPool *coll, size_t *out, int depth) {
    size_t total = 0;
    int i, count;

    if (!v || !out || depth > FLAT_JSON_MAX_DEPTH) return -1;
    switch (v->tag) {
    case VAL_NULL: total = 4; break;
    case VAL_BOOL: total = v->u.boolean ? 4 : 5; break;
    case VAL_NUMBER: total = 128; break;
    case VAL_STR_INLINE:
        if (v->u.ins.len > (SIZE_MAX - 2) / 6) return -1;
        total = (size_t)v->u.ins.len * 6 + 2;
        break;
    case VAL_STR_REF: {
        size_t len = 0;
        if (!flat_pool_read(pool, v->u.ref_id, &len) || len > (SIZE_MAX - 2) / 6)
            return -1;
        total = len * 6 + 2;
        break;
    }
    case VAL_LIST:
        if (flat_list_len(coll, v->u.coll_id, &count) != 0 || count < 0) return -1;
        total = 2;
        for (i = 0; i < count; i++) {
            FlatValue item;
            size_t child;
            if (flat_list_get(coll, v->u.coll_id, i, &item) != 0 ||
                json_stringify_bound(&item, pool, coll, &child, depth + 1) != 0 ||
                json_size_add(&total, child) != 0 || (i && json_size_add(&total, 1) != 0))
                return -1;
        }
        break;
    case VAL_OBJECT:
        if (flat_obj_len(coll, v->u.coll_id, &count) != 0 || count < 0) return -1;
        total = 2;
        for (i = 0; i < count; i++) {
            const char *key = NULL;
            FlatValue item;
            size_t child, key_len;
            if (flat_obj_entry_at(coll, v->u.coll_id, i, &key, NULL) != 0 || !key ||
                flat_obj_get(coll, v->u.coll_id, key, &item) != 0) return -1;
            key_len = strlen(key);
            if (key_len > (SIZE_MAX - 3) / 6 ||
                json_stringify_bound(&item, pool, coll, &child, depth + 1) != 0 ||
                json_size_add(&total, key_len * 6 + 3) != 0 ||
                json_size_add(&total, child) != 0 || (i && json_size_add(&total, 1) != 0))
                return -1;
        }
        break;
    default: return -1;
    }
    *out = total;
    return 0;
}

int flat_native_json_stringify(FlatNativeCtx *ctx) {
    FlatValue v;
    char *token = NULL;
    size_t capacity = 0;
    uint32_t ref;
    int rc = -1;

    if (!ctx->out || !ctx->io_status) return -1;
    *ctx->io_status = FLAT_IO_OK;
    if (flat_native_parse_expr(ctx, ctx->inner, &v) != 0 ||
        json_stringify_bound(&v, ctx->pool, ctx->coll, &capacity, 0) != 0 ||
        capacity == SIZE_MAX) goto done;
    token = malloc(capacity + 1);
    if (!token) goto done;
    if (flat_json_stringify(&v, ctx->pool, ctx->coll, token, capacity + 1) != 0) goto done;
    if (flat_pool_alloc_copy(ctx->pool, token, strlen(token), &ref) != 0 ||
        flat_value_set_str_ref(ctx->out, ref) != 0) goto done;
    rc = 0;
done:
    free(token);
    if (rc != 0) *ctx->io_status = FLAT_IO_ERR;
    return rc;
}

static int parse_json_string(FlatNativeCtx *ctx,
                             int (*parse_fn)(const char *, FlatValue *, FlatStringPool *,
                                             FlatCollectionPool *)) {
    char *token = NULL;
    size_t token_len = 0;
    int rc = -1;

    if (!ctx->out || !ctx->io_status) return -1;
    *ctx->io_status = FLAT_IO_OK;
    if (string_from_inner(ctx, &token, &token_len) == 0) {
        (void)token_len;
        rc = parse_fn(flat_native_trim(token), ctx->out, ctx->pool, ctx->coll);
    }
    free(token);
    if (rc != 0) *ctx->io_status = FLAT_IO_ERR;
    return rc;
}

int flat_native_json_parse(FlatNativeCtx *ctx) {
    return parse_json_string(ctx, flat_json_parse);
}

int flat_native_json_parse_list(FlatNativeCtx *ctx) {
    return parse_json_string(ctx, flat_json_parse_list);
}

int flat_native_json_parse_object(FlatNativeCtx *ctx) {
    return parse_json_string(ctx, flat_json_parse_object);
}

int flat_native_json_parse_bools(FlatNativeCtx *ctx) {
    return parse_json_string(ctx, flat_json_parse_bools);
}
