#include "flat_number.h"
#include "flat_locale.h"
#include "flat_math_gpu_calc.h"
#include "flat_math_gpu_ir.h"
#include "flat_native_util.h"
#include "flat_obj_path.h"
#include "flat_slot_type.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const FlatValue *vars;
    int var_count;
    const char (*var_names)[64];
    FlatStringPool *pool;
    FlatCollectionPool *coll;
    FlatMathGpuCalcErr err;
    const FlatSlotType *var_slot_types;
    const uint8_t *var_has_slot_type;
    int homo_set;
    int list_mode;
    int list_index;
    FlatSlotType homo;
    char type_panic[64];
} EvalContext;

static void set_err(EvalContext *ctx, FlatMathGpuCalcErr err) {
    if (ctx && ctx->err == FLAT_MATH_GPU_CALC_OK) ctx->err = err;
}

static int finite_result(double value, EvalContext *ctx) {
    if (!isfinite(value)) {
        set_err(ctx, FLAT_MATH_GPU_CALC_RANGE);
        return -1;
    }
    return 0;
}

static void calc_type_panic(EvalContext *ctx) {
    if (!ctx) return;
    ctx->err = FLAT_MATH_GPU_CALC_TYPE_STRICT;
    snprintf(ctx->type_panic, sizeof ctx->type_panic, "%s", "type.calc.type");
}

static void calc_var_slot_contract(EvalContext *ctx, int vi) {
    const FlatSlotType *st;
    if (!ctx || vi < 0 || !ctx->var_has_slot_type || !ctx->var_slot_types) return;
    if (!ctx->var_has_slot_type[vi]) {
        if (ctx->homo_set) calc_type_panic(ctx);
        return;
    }
    st = &ctx->var_slot_types[vi];
    if (!flat_slot_type_is_numeric(st)) {
        calc_type_panic(ctx);
        return;
    }
    if (ctx->homo_set) {
        if (!flat_slot_type_equals(st, &ctx->homo)) calc_type_panic(ctx);
        return;
    }
    ctx->homo = *st;
    ctx->homo_set = 1;
}

static int find_root(const char *path, char name[64], const char **tail) {
    size_t n = 0;
    while (path[n] && path[n] != '.' && path[n] != '[') n++;
    if (n == 0 || n >= 64) return -1;
    memcpy(name, path, n);
    name[n] = '\0';
    *tail = path + n;
    return 0;
}

static double eval_node(const FlatMathGpuIr *ir, int index, EvalContext *ctx, size_t depth) {
    const FlatMathGpuIrNode *node;
    double a, b, result;
    if (!ctx || ctx->err != FLAT_MATH_GPU_CALC_OK) return 0.0;
    if (depth > flat_math_gpu_ir_node_count(ir)) {
        set_err(ctx, FLAT_MATH_GPU_CALC_SYNTAX);
        return 0.0;
    }
    node = flat_math_gpu_ir_node(ir, (size_t)index);
    if (!node) {
        set_err(ctx, FLAT_MATH_GPU_CALC_SYNTAX);
        return 0.0;
    }
    switch (node->op) {
    case FLAT_MATH_GPU_IR_NUMBER:
        return node->number;
    case FLAT_MATH_GPU_IR_VARIABLE:
    case FLAT_MATH_GPU_IR_PATH: {
        char name[64];
        const char *tail = "";
        int vi;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (find_root(node->text, name, &tail) != 0) {
                set_err(ctx, FLAT_MATH_GPU_CALC_SYNTAX);
                return 0.0;
            }
        } else {
            if (!node->text || strlen(node->text) >= sizeof name) {
                set_err(ctx, FLAT_MATH_GPU_CALC_SYNTAX);
                return 0.0;
            }
            strcpy(name, node->text);
        }
        vi = flat_native_find_var(name, ctx->var_count, ctx->var_names);
        if (vi < 0) {
            set_err(ctx, FLAT_MATH_GPU_CALC_UNKNOWN_VAR);
            return 0.0;
        }
        if (!ctx->list_mode || ctx->vars[vi].tag == VAL_NUMBER)
            calc_var_slot_contract(ctx, vi);
        if (ctx->err != FLAT_MATH_GPU_CALC_OK) return 0.0;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (ctx->list_mode) {
                FlatValue resolved = ctx->vars[vi];
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, ctx->pool, ctx->coll,
                        (FlatValue *)ctx->vars, ctx->var_count, ctx->var_names, &pe) != 0) {
                    set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
                    return 0.0;
                }
                if (resolved.tag == VAL_LIST) {
                    FlatValue item;
                    if (flat_list_get(ctx->coll, resolved.u.coll_id, ctx->list_index, &item) != 0 ||
                        item.tag != VAL_NUMBER) {
                        set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
                        return 0.0;
                    }
                    return flat_number_as_f64(&item);
                }
                if (resolved.tag != VAL_NUMBER) {
                    set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
                    return 0.0;
                }
                return flat_number_as_f64(&resolved);
            } else {
                const char *cursor = tail;
                FlatPathErr pe = FLAT_PATH_OK;
                result = flat_path_resolve_number(name, &cursor, ctx->coll, ctx->pool,
                                                  ctx->vars, ctx->var_count, ctx->var_names, &pe);
                if (pe != FLAT_PATH_OK) {
                    set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
                    return 0.0;
                }
                return result;
            }
        }
        if (!ctx->vars) {
            set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
            return 0.0;
        }
        if (ctx->vars[vi].tag == VAL_LIST && ctx->list_mode) {
            FlatValue item;
            if (flat_list_get(ctx->coll, ctx->vars[vi].u.coll_id, ctx->list_index, &item) != 0 ||
                item.tag != VAL_NUMBER) {
                set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
                return 0.0;
            }
            return flat_number_as_f64(&item);
        }
        if (ctx->vars[vi].tag != VAL_NUMBER) {
            set_err(ctx, FLAT_MATH_GPU_CALC_TYPE);
            return 0.0;
        }
        return flat_number_as_f64(&ctx->vars[vi]);
    }
    case FLAT_MATH_GPU_IR_POS:
        a = eval_node(ir, node->left, ctx, depth + 1);
        return ctx->err == FLAT_MATH_GPU_CALC_OK ? a : 0.0;
    case FLAT_MATH_GPU_IR_NEG:
        a = eval_node(ir, node->left, ctx, depth + 1);
        if (ctx->err != FLAT_MATH_GPU_CALC_OK) return 0.0;
        result = -a;
        return finite_result(result, ctx) == 0 ? result : 0.0;
    default:
        break;
    }
    a = eval_node(ir, node->left, ctx, depth + 1);
    if (ctx->err != FLAT_MATH_GPU_CALC_OK) return 0.0;
    b = eval_node(ir, node->right, ctx, depth + 1);
    if (ctx->err != FLAT_MATH_GPU_CALC_OK) return 0.0;
    switch (node->op) {
    case FLAT_MATH_GPU_IR_ADD: result = a + b; break;
    case FLAT_MATH_GPU_IR_SUB: result = a - b; break;
    case FLAT_MATH_GPU_IR_MUL: result = a * b; break;
    case FLAT_MATH_GPU_IR_DIV:
        if (b == 0.0) { set_err(ctx, FLAT_MATH_GPU_CALC_DIVZERO); return 0.0; }
        result = a / b; break;
    case FLAT_MATH_GPU_IR_MOD:
        if (b == 0.0) { set_err(ctx, FLAT_MATH_GPU_CALC_DIVZERO); return 0.0; }
        result = fmod(a, b); break;
    case FLAT_MATH_GPU_IR_FLOOR_MOD:
        if (b == 0.0) { set_err(ctx, FLAT_MATH_GPU_CALC_DIVZERO); return 0.0; }
        result = a - floor(a / b) * b; break;
    case FLAT_MATH_GPU_IR_POW: result = pow(a, b); break;
    default: set_err(ctx, FLAT_MATH_GPU_CALC_SYNTAX); return 0.0;
    }
    return finite_result(result, ctx) == 0 ? result : 0.0;
}

const char *flat_math_gpu_calc_reason(FlatMathGpuCalcErr err, char *buf, size_t buf_sz) {
    const char *sub = "math_gpu.calc";
    switch (err) {
    case FLAT_MATH_GPU_CALC_SYNTAX: sub = "math_gpu.calc.syntax"; break;
    case FLAT_MATH_GPU_CALC_UNKNOWN_VAR: sub = "math_gpu.calc.unknown_var"; break;
    case FLAT_MATH_GPU_CALC_TYPE: sub = "math_gpu.calc.type"; break;
    case FLAT_MATH_GPU_CALC_DIVZERO: sub = "math_gpu.calc.divzero"; break;
    case FLAT_MATH_GPU_CALC_RANGE: sub = "math_gpu.calc.range"; break;
    case FLAT_MATH_GPU_CALC_TYPE_STRICT: sub = "type.calc.type"; break;
    default: break;
    }
    if (buf && buf_sz > 0) snprintf(buf, buf_sz, "%s", sub);
    return sub;
}

static FlatMathGpuCalcErr calc_parse(const char *expr, FlatMathGpuIr **out) {
    FlatMathGpuIrErr pe;
    pe = flat_math_gpu_ir_parse(expr, out);
    if (pe == FLAT_MATH_GPU_IR_OK) return FLAT_MATH_GPU_CALC_OK;
    if (pe == FLAT_MATH_GPU_IR_RANGE || pe == FLAT_MATH_GPU_IR_MEMORY)
        return FLAT_MATH_GPU_CALC_RANGE;
    return FLAT_MATH_GPU_CALC_SYNTAX;
}

static FlatMathGpuCalcErr calc_eval_ir(const FlatMathGpuIr *ir, EvalContext *ctx, double *out) {
    double value;
    if (!ir || !ctx || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    value = eval_node(ir, flat_math_gpu_ir_root(ir), ctx, 0);
    if (ctx->err != FLAT_MATH_GPU_CALC_OK) return ctx->err;
    if (finite_result(value, ctx) != 0) return ctx->err;
    *out = value;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_run(const char *expr, EvalContext *ctx, double *out) {
    FlatMathGpuIr *ir = NULL;
    FlatMathGpuCalcErr err;
    if (!expr || !ctx || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    err = calc_parse(expr, &ir);
    if (err == FLAT_MATH_GPU_CALC_OK) err = calc_eval_ir(ir, ctx, out);
    flat_math_gpu_ir_destroy(ir);
    return err;
}

static FlatMathGpuCalcErr calc_list_length(const FlatMathGpuIr *ir,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll, int *out_len) {
    int length = -1;
    size_t i;
    for (i = 0; i < flat_math_gpu_ir_node_count(ir); i++) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        int vi, n;
        FlatValue resolved;
        if (!node || (node->op != FLAT_MATH_GPU_IR_VARIABLE &&
                      node->op != FLAT_MATH_GPU_IR_PATH)) continue;
        if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            if (!vars) return FLAT_MATH_GPU_CALC_TYPE;
            resolved = vars[vi];
        } else {
            char root[64];
            const char *tail = NULL;
            const char *cursor;
            FlatPathErr pe = FLAT_PATH_OK;
            if (find_root(node->text, root, &tail) != 0) return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            if (!vars) return FLAT_MATH_GPU_CALC_TYPE;
            resolved = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, &resolved, (FlatStringPool *)pool, coll,
                    (FlatValue *)vars, var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        }
        if (resolved.tag == VAL_NUMBER) continue;
        if (resolved.tag != VAL_LIST || flat_list_len(coll, resolved.u.coll_id, &n) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (length < 0) length = n;
        else if (length != n) return FLAT_MATH_GPU_CALC_TYPE;
    }
    if (length < 0) return FLAT_MATH_GPU_CALC_TYPE;
    *out_len = length;
    return FLAT_MATH_GPU_CALC_OK;
}

FlatMathGpuCalcErr flat_math_gpu_calc_eval(const char *expr, const FlatValue *vars, int var_count,
                                    const char (*var_names)[64], FlatStringPool *pool,
                                    FlatCollectionPool *coll, double *out) {
    EvalContext ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.vars = vars; ctx.var_count = var_count; ctx.var_names = var_names;
    ctx.pool = pool; ctx.coll = coll; ctx.err = FLAT_MATH_GPU_CALC_OK;
    return calc_run(expr, &ctx, out);
}

FlatMathGpuCalcErr flat_math_gpu_calc_eval_strict(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, double *out, char *type_panic, size_t type_panic_sz) {
    EvalContext ctx;
    FlatMathGpuCalcErr err;
    memset(&ctx, 0, sizeof ctx);
    ctx.vars = vars; ctx.var_count = var_count; ctx.var_names = var_names;
    ctx.pool = pool; ctx.coll = coll; ctx.var_slot_types = var_slot_types;
    ctx.var_has_slot_type = var_has_slot_type; ctx.err = FLAT_MATH_GPU_CALC_OK;
    err = calc_run(expr, &ctx, out);
    if (err == FLAT_MATH_GPU_CALC_TYPE_STRICT && type_panic && type_panic_sz > 0)
        snprintf(type_panic, type_panic_sz, "%s", ctx.type_panic[0] ? ctx.type_panic : "type.calc.type");
    return err;
}

FlatMathGpuCalcErr flat_math_gpu_calc_eval_list(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, FlatValue *out, char *type_panic, size_t type_panic_sz) {
    FlatMathGpuIr *ir = NULL;
    FlatMathGpuCalcErr err;
    EvalContext ctx;
    FlatValue *items = NULL;
    int length = 0, i;
    uint32_t list_id;

    if (!expr || !vars || !var_names || !pool || !coll || !out)
        return FLAT_MATH_GPU_CALC_SYNTAX;
    err = calc_parse(expr, &ir);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    err = calc_list_length(ir, vars, var_count, var_names, pool, coll, &length);
    if (err != FLAT_MATH_GPU_CALC_OK) {
        flat_math_gpu_ir_destroy(ir);
        return err;
    }
    if (length > 0) {
        items = (FlatValue *)calloc((size_t)length, sizeof(*items));
        if (!items) { flat_math_gpu_ir_destroy(ir); return FLAT_MATH_GPU_CALC_RANGE; }
    }
    for (i = 0; i < length; i++) {
        double value;
        memset(&ctx, 0, sizeof ctx);
        ctx.vars = vars; ctx.var_count = var_count; ctx.var_names = var_names;
        ctx.pool = pool; ctx.coll = coll; ctx.err = FLAT_MATH_GPU_CALC_OK;
        ctx.var_slot_types = var_slot_types; ctx.var_has_slot_type = var_has_slot_type;
        ctx.list_mode = 1; ctx.list_index = i;
        err = calc_eval_ir(ir, &ctx, &value);
        if (err != FLAT_MATH_GPU_CALC_OK) {
            if (err == FLAT_MATH_GPU_CALC_TYPE_STRICT && type_panic && type_panic_sz > 0)
                snprintf(type_panic, type_panic_sz, "%s", ctx.type_panic[0] ? ctx.type_panic : "type.calc.type");
            free(items); flat_math_gpu_ir_destroy(ir); return err;
        }
        flat_value_set_number(&items[i], value);
    }
    if (flat_list_build(coll, pool, items, length, &list_id) != 0) {
        free(items); flat_math_gpu_ir_destroy(ir); return FLAT_MATH_GPU_CALC_RANGE;
    }
    flat_value_set_list(out, list_id);
    free(items);
    flat_math_gpu_ir_destroy(ir);
    return FLAT_MATH_GPU_CALC_OK;
}
