#include "flat_math_gpu_calc.h"
#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_tag.h"
#include "flat_native_util.h"

#include <stdio.h>
#include <string.h>

static int math_gpu_string_value(FlatNativeCtx *ctx, const FlatValue *v, char *out,
                                 size_t out_sz) {
    if (!ctx || !v || !out || out_sz == 0) return -1;
    if (v->tag == VAL_STR_INLINE) {
        if ((size_t)v->u.ins.len + 1 > out_sz) return -1;
        memcpy(out, v->u.ins.bytes, v->u.ins.len);
        out[v->u.ins.len] = '\0';
        return 0;
    }
    if (v->tag == VAL_STR_REF && ctx->pool) {
        size_t len = 0;
        const uint8_t *p = flat_pool_read(ctx->pool, v->u.ref_id, &len);
        if (!p || len + 1 > out_sz) return -1;
        memcpy(out, p, len);
        out[len] = '\0';
        return 0;
    }
    return -1;
}

int flat_native_math_gpu_calc_list(FlatNativeCtx *ctx) {
    char inner[4096];
    char *operands;
    FlatValue expr_value;
    char expr[4096];
    int lossy = 0;
    FlatMathGpuCalcErr err;
    char type_panic[64] = {0};

    if (!ctx || !ctx->out || !ctx->io_status) return -1;
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    snprintf(inner, sizeof inner, "%s", ctx->inner ? ctx->inner : "");
    /* vm_native_attach_inner() has already removed the optional tag section. */
    operands = flat_native_trim(inner);
    if (flat_native_parse_expr(ctx, operands, &expr_value) != 0 ||
        math_gpu_string_value(ctx, &expr_value, expr, sizeof expr) != 0 || expr[0] == '\0') {
        *ctx->io_status = FLAT_IO_ERR;
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", "math_gpu.calc.arg");
        return -1;
    }
    /* The VM supplies the already-split optional tag expression in ctx->tag_expr. */
    if (ctx->tag_expr && ctx->tag_expr[0] != '\0' && flat_native_tag_resolve_lossy(
            ctx, FLAT_NATIVE_MATH_GPU_CALC_LIST, &lossy) != 0) {
        *ctx->io_status = FLAT_IO_ERR;
        return -1;
    }
    err = flat_math_gpu_calc_eval_list_lossy(
        expr, ctx->vars, ctx->var_count, ctx->var_names, ctx->pool, ctx->coll,
        ctx->var_slot_types, ctx->var_has_slot_type, lossy, ctx->out, type_panic,
        sizeof type_panic);
    if (err != FLAT_MATH_GPU_CALC_OK) {
        *ctx->io_status = FLAT_IO_ERR;
        if (err == FLAT_MATH_GPU_CALC_TYPE_STRICT && type_panic[0])
            snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", type_panic);
        else
            flat_math_gpu_calc_reason(err, ctx->panic_detail, sizeof ctx->panic_detail);
        return -1;
    }
    return 0;
}


int flat_native_math_gpu_calc(FlatNativeCtx *ctx) {
    char inner[4096], expr[4096];
    char *operands;
    FlatValue expr_value;
    FlatMathGpuCalcErr err;
    char type_panic[64] = {0};

    if (!ctx || !ctx->out || !ctx->io_status) return -1;
    ctx->panic_detail[0] = '\0';
    *ctx->io_status = FLAT_IO_OK;
    snprintf(inner, sizeof inner, "%s", ctx->inner ? ctx->inner : "");
    operands = flat_native_trim(inner);
    if (flat_native_parse_expr(ctx, operands, &expr_value) != 0 ||
        math_gpu_string_value(ctx, &expr_value, expr, sizeof expr) != 0 || expr[0] == '\0') {
        *ctx->io_status = FLAT_IO_ERR;
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", "math_gpu.calc.arg");
        return -1;
    }
    err = flat_math_gpu_calc_eval(expr, ctx->vars, ctx->var_count, ctx->var_names,
        ctx->pool, ctx->coll, ctx->var_slot_types, ctx->var_has_slot_type,
        ctx->out, type_panic, sizeof type_panic);
    if (err != FLAT_MATH_GPU_CALC_OK) {
        *ctx->io_status = FLAT_IO_ERR;
        if (err == FLAT_MATH_GPU_CALC_TYPE_STRICT && type_panic[0])
            snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", type_panic);
        else
            flat_math_gpu_calc_reason(err, ctx->panic_detail, sizeof ctx->panic_detail);
        return -1;
    }
    return 0;
}
