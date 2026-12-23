#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_slot_type.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int guard_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    if (ctx && why) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    }
    return -1;
}

static int string_from_inner(FlatNativeCtx *ctx, char *token, size_t token_size) {
    FlatValue src;
    char inner_buf[4096];

    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &src) != 0) {
        return -1;
    }
    if (src.tag != VAL_STR_INLINE && src.tag != VAL_STR_REF) {
        return -1;
    }
    if (src.tag == VAL_STR_INLINE) {
        snprintf(token, token_size, "%s", src.u.ins.bytes);
    } else {
        size_t len = 0;
        const uint8_t *bp = flat_pool_read(ctx->pool, src.u.ref_id, &len);
        if (!bp || len >= token_size) {
            return -1;
        }
        memcpy(token, bp, len);
        token[len] = '\0';
    }
    return 0;
}

static int guard_eval_to_bool(FlatNativeCtx *ctx, int invert) {
    char expr_buf[2048];
    char guard_panic[64];
    uint8_t *has_ty = NULL;
    FlatSlotType *slot_ty = NULL;
    int grc;
    int i;
    int pass;

    if (!ctx || !ctx->out || !ctx->io_status || !ctx->vars || ctx->var_count < 0) {
        return guard_fail(ctx, "guard.eval");
    }
    if (string_from_inner(ctx, expr_buf, sizeof expr_buf) != 0) {
        return guard_fail(ctx, "guard.eval.type");
    }
    if (expr_buf[0] == '\0') {
        return guard_fail(ctx, "guard.eval.expr");
    }

    if (ctx->var_count > 0) {
        has_ty = (uint8_t *)calloc((size_t)ctx->var_count, sizeof *has_ty);
        slot_ty = (FlatSlotType *)calloc((size_t)ctx->var_count, sizeof *slot_ty);
        if (!has_ty || !slot_ty) {
            free(has_ty);
            free(slot_ty);
            return guard_fail(ctx, "memory.alloc");
        }
        for (i = 0; i < ctx->var_count; i++) {
            if (ctx->var_has_slot_type && ctx->var_has_slot_type[i]) {
                has_ty[i] = 1;
                slot_ty[i] = ctx->var_slot_types[i];
            } else {
                flat_slot_type_clear(&slot_ty[i]);
            }
        }
    }

    grc = flat_value_eval_guard(
        flat_native_trim(expr_buf), ctx->vars, ctx->var_count, ctx->var_names, ctx->pool,
        ctx->coll, has_ty, slot_ty, guard_panic, sizeof guard_panic, (void *)ctx);
    free(has_ty);
    free(slot_ty);

    if (grc < 0) {
        return guard_fail(ctx, guard_panic[0] ? guard_panic : "type.compare.incompatible");
    }
    pass = grc ? 1 : 0;
    if (invert) {
        pass = pass ? 0 : 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, pass);
}

int flat_native_guard_truly(FlatNativeCtx *ctx) {
    return guard_eval_to_bool(ctx, 0);
}

int flat_native_guard_falsely(FlatNativeCtx *ctx) {
    return guard_eval_to_bool(ctx, 1);
}