#include "flat_number.h"
#include "flat_locale.h"
#include "flat_math_gpu_calc.h"
#include "flat_math_gpu_ir.h"
#include "flat_math_gpu_runtime.h"
#include "flat_math_gpu_add_s32_spv.h"
#include "flat_math_gpu_ir_typed32_spv.h"
#include "flat_math_gpu_ir_typed64_spv.h"
#include "flat_math_gpu_ir_f64_spv.h"
#include "flat_math_gpu_f64_spv.h"
#include "flat_math_gpu_reduce_f32_spv.h"
#include "flat_math_gpu_reduce_f64_spv.h"
#include "flat_math_gpu_reduce_i32_spv.h"
#include "flat_math_gpu_reduce_i64_spv.h"
#include "flat_native_util.h"
#include "flat_obj_path.h"
#include "flat_slot_type.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int find_root(const char *path, char name[64], const char **tail) {
    size_t n = 0;
    while (path[n] && path[n] != '.' && path[n] != '[') n++;
    if (n == 0 || n >= 64) return -1;
    memcpy(name, path, n);
    name[n] = '\0';
    *tail = path + n;
    return 0;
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
    case FLAT_MATH_GPU_CALC_UNSUPPORTED: sub = "math_gpu.calc.gpu_unsupported"; break;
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

static int calc_ir_kind_is_float(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_F32 || kind == FLAT_SLOT_TYPE_F64;
}

static int calc_ir_op_is_f32_reduction(FlatMathGpuIrOp op) {
    return op == FLAT_MATH_GPU_IR_CALL_SUM || op == FLAT_MATH_GPU_IR_CALL_MIN ||
           op == FLAT_MATH_GPU_IR_CALL_MAX;
}

static int calc_ir_op_is_f32_gpu_aggregate(FlatMathGpuIrOp op) {
    return calc_ir_op_is_f32_reduction(op) || op == FLAT_MATH_GPU_IR_CALL_AVG;
}

static int calc_ir_op_allows_empty_aggregate_list(FlatMathGpuIrOp op) {
    return op == FLAT_MATH_GPU_IR_CALL_SUM || op == FLAT_MATH_GPU_IR_CALL_COUNT;
}

static int calc_ir_op_is_aggregate_call(FlatMathGpuIrOp op) {
    return calc_ir_op_is_f32_gpu_aggregate(op) || op == FLAT_MATH_GPU_IR_CALL_COUNT;
}

static int calc_ir_op_is_filter(FlatMathGpuIrOp op) {
    return op == FLAT_MATH_GPU_IR_CALL_FILTER;
}

static int calc_ir_op_is_avg(FlatMathGpuIrOp op) {
    return calc_ir_op_is_f32_gpu_aggregate(op) && !calc_ir_op_is_f32_reduction(op);
}

static FlatMathGpuReduceF32Op calc_ir_reduction_op(FlatMathGpuIrOp op) {
    if (op == FLAT_MATH_GPU_IR_CALL_MIN) return FLAT_MATH_GPU_REDUCE_F32_MIN;
    if (op == FLAT_MATH_GPU_IR_CALL_MAX) return FLAT_MATH_GPU_REDUCE_F32_MAX;
    return FLAT_MATH_GPU_REDUCE_F32_SUM;
}

static FlatMathGpuReduceF64Op calc_ir_reduction_op_f64(FlatMathGpuIrOp op) {
    if (op == FLAT_MATH_GPU_IR_CALL_MIN) return FLAT_MATH_GPU_REDUCE_F64_MIN;
    if (op == FLAT_MATH_GPU_IR_CALL_MAX) return FLAT_MATH_GPU_REDUCE_F64_MAX;
    return FLAT_MATH_GPU_REDUCE_F64_SUM;
}

static FlatSlotTypeKind calc_ir_calc_aggregate_scalar_kind(
        const FlatMathGpuIr *ir, int root_index) {
    const FlatMathGpuIrNode *root = flat_math_gpu_ir_node(ir, (size_t)root_index);
    const FlatMathGpuIrNode *arg;
    if (!root || !root->type_known) return FLAT_SLOT_TYPE_NONE;
    if (root->type_kind == FLAT_SLOT_TYPE_F64) return FLAT_SLOT_TYPE_F64;
    if (root->type_kind == FLAT_SLOT_TYPE_F32) return FLAT_SLOT_TYPE_F32;
    if (root->type_kind == FLAT_SLOT_TYPE_S8) return FLAT_SLOT_TYPE_S8;
    if (root->type_kind == FLAT_SLOT_TYPE_U8) return FLAT_SLOT_TYPE_U8;
    if (root->type_kind == FLAT_SLOT_TYPE_S16) return FLAT_SLOT_TYPE_S16;
    if (root->type_kind == FLAT_SLOT_TYPE_U16) return FLAT_SLOT_TYPE_U16;
    if (root->type_kind == FLAT_SLOT_TYPE_S32) return FLAT_SLOT_TYPE_S32;
    if (root->type_kind == FLAT_SLOT_TYPE_U32) return FLAT_SLOT_TYPE_U32;
    if (root->type_kind == FLAT_SLOT_TYPE_S64 &&
        root->op == FLAT_MATH_GPU_IR_CALL_COUNT && root->left >= 0) {
        arg = flat_math_gpu_ir_node(ir, (size_t)root->left);
        if (arg && arg->type_known) return arg->type_kind;
    }
    if (root->type_kind == FLAT_SLOT_TYPE_S64) return FLAT_SLOT_TYPE_S64;
    if (root->type_kind == FLAT_SLOT_TYPE_U64) return FLAT_SLOT_TYPE_U64;
    return FLAT_SLOT_TYPE_F32;
}

static int calc_ir_kind_is_width32_reduce_domain(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_S8 || kind == FLAT_SLOT_TYPE_U8 ||
           kind == FLAT_SLOT_TYPE_S16 || kind == FLAT_SLOT_TYPE_U16 ||
           kind == FLAT_SLOT_TYPE_S32 || kind == FLAT_SLOT_TYPE_U32;
}

static int calc_ir_width32_reduce_is_unsigned(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_U8 || kind == FLAT_SLOT_TYPE_U16 ||
           kind == FLAT_SLOT_TYPE_U32;
}

static uint64_t calc_ir_width32_unsigned_max(FlatSlotTypeKind kind) {
    if (kind == FLAT_SLOT_TYPE_U8 || kind == FLAT_SLOT_TYPE_S8)
        return 0xffu;
    if (kind == FLAT_SLOT_TYPE_U16 || kind == FLAT_SLOT_TYPE_S16)
        return 0xffffu;
    return 0xffffffffu;
}

static int calc_ir_kind_is_width64_reduce_domain(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_S64 || kind == FLAT_SLOT_TYPE_U64;
}

static int calc_ir_width64_reduce_is_unsigned(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_U64;
}

static FlatNumStor calc_ir_width64_num_stor(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_U64 ? FLAT_NUM_STOR_U64 : FLAT_NUM_STOR_S64;
}

static FlatMathGpuReduceI32Op calc_ir_reduction_op_i32(FlatMathGpuIrOp op) {
    if (op == FLAT_MATH_GPU_IR_CALL_MIN) return FLAT_MATH_GPU_REDUCE_I32_MIN;
    if (op == FLAT_MATH_GPU_IR_CALL_MAX) return FLAT_MATH_GPU_REDUCE_I32_MAX;
    return FLAT_MATH_GPU_REDUCE_I32_SUM;
}

static int calc_ir_kind_is_signed(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_S8 || kind == FLAT_SLOT_TYPE_S16 ||
           kind == FLAT_SLOT_TYPE_S32 || kind == FLAT_SLOT_TYPE_S64;
}

static int calc_ir_kind_is_unsigned(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_U8 || kind == FLAT_SLOT_TYPE_U16 ||
           kind == FLAT_SLOT_TYPE_U32 || kind == FLAT_SLOT_TYPE_U64;
}

static int calc_ir_kind_bits(FlatSlotTypeKind kind) {
    switch (kind) {
    case FLAT_SLOT_TYPE_S8: case FLAT_SLOT_TYPE_U8: return 8;
    case FLAT_SLOT_TYPE_S16: case FLAT_SLOT_TYPE_U16: return 16;
    case FLAT_SLOT_TYPE_S32: case FLAT_SLOT_TYPE_U32: return 32;
    case FLAT_SLOT_TYPE_S64: case FLAT_SLOT_TYPE_U64: return 64;
    default: return 0;
    }
}

static FlatSlotTypeKind calc_ir_kind_from_value(const FlatValue *value) {
    if (!value) return FLAT_SLOT_TYPE_NONE;
    if (value->tag == VAL_BOOL) return FLAT_SLOT_TYPE_B;
    if (value->tag != VAL_NUMBER) return FLAT_SLOT_TYPE_NONE;
    return flat_number_stor_to_slot_kind(flat_number_stor(value));
}

/* Untyped whole scalars such as `scale = 2` often store as F64 while behaving as
 * S32 in mixed integer list expressions. Decimal literals keep float semantics. */
static FlatSlotTypeKind calc_ir_scalar_kind_untyped(const FlatValue *value) {
    FlatSlotTypeKind kind = calc_ir_kind_from_value(value);
    double d;
    if (!value || value->tag != VAL_NUMBER) return kind;
    if (kind != FLAT_SLOT_TYPE_F64 && calc_ir_kind_bits(kind) <= 32) return kind;
    if (flat_number_class(value) == FLAT_NUM_CLASS_DECIMAL ||
        flat_number_stor(value) == FLAT_NUM_STOR_F32)
        return kind != FLAT_SLOT_TYPE_NONE ? kind : FLAT_SLOT_TYPE_F64;
    d = flat_number_as_f64(value);
    if (d >= -2147483648.0 && d <= 2147483647.0 && d == trunc(d))
        return FLAT_SLOT_TYPE_S32;
    return kind;
}

static int calc_ir_value_f64_pair(const FlatValue *value, uint32_t pair[2]) {
    double d;
    uint64_t bits;
    if (!value || !pair || value->tag != VAL_NUMBER) return -1;
    d = flat_number_as_f64(value);
    if (!isfinite(d)) return -1;
    memcpy(&bits, &d, sizeof bits);
    pair[0] = (uint32_t)bits;
    pair[1] = (uint32_t)(bits >> 32);
    return 0;
}

/* IEEE-754 binary64 has 53 significant binary digits. An integer is
 * exactly representable when all bits below its leading 53 bits are zero. */
static int calc_ir_u64_exact_f64(uint64_t value) {
    unsigned bits = 0;
    uint64_t probe = value;
    unsigned shift;
    if (value == 0) return 1;
    while (probe) { ++bits; probe >>= 1; }
    if (bits <= 53u) return 1;
    shift = bits - 53u;
    return (value & ((((uint64_t)1) << shift) - 1u)) == 0;
}

static int calc_ir_integer_exact_f64(const FlatValue *value) {
    FlatNumStor storage;
    uint64_t magnitude;
    int64_t signed_value;
    if (!value || value->tag != VAL_NUMBER) return 0;
    storage = flat_number_stor(value);
    switch (storage) {
    case FLAT_NUM_STOR_U8: case FLAT_NUM_STOR_U16:
    case FLAT_NUM_STOR_U32:
        return 1;
    case FLAT_NUM_STOR_U64:
        return calc_ir_u64_exact_f64(value->u.number.payload.u64);
    case FLAT_NUM_STOR_S8: case FLAT_NUM_STOR_S16:
    case FLAT_NUM_STOR_S32:
        return 1;
    case FLAT_NUM_STOR_S64:
        signed_value = value->u.number.payload.i64;
        magnitude = signed_value < 0 ? (uint64_t)(-(signed_value + 1)) + 1u :
                                      (uint64_t)signed_value;
        return calc_ir_u64_exact_f64(magnitude);
    default:
        return 1;
    }
}

/* Returns 1 if any typed S64/U64 leaf would lose integer precision when
 * promoted to F64, 0 when all such leaves are exact. */
static int calc_ir_subtree_has_inexact_typed_s64_u64(
        const FlatMathGpuIr *ir, int index, const FlatValue *vars, int var_count,
        const char (*var_names)[64], FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    const FlatMathGpuIrNode *node;
    int inexact = 0;
    if (!ir || index < 0) return 0;
    node = flat_math_gpu_ir_node(ir, (size_t)index);
    if (!node) return 0;
    if (node->op == FLAT_MATH_GPU_IR_NUMBER &&
        (node->type_kind == FLAT_SLOT_TYPE_S64 || node->type_kind == FLAT_SLOT_TYPE_U64))
        inexact = !calc_ir_integer_exact_f64(&node->number_value);
    else if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
        int vi = flat_native_find_var(node->text, var_count, var_names);
        if (vi >= 0 && var_has_slot_type && var_slot_types && var_has_slot_type[vi] &&
            (var_slot_types[vi].kind == FLAT_SLOT_TYPE_S64 ||
             var_slot_types[vi].kind == FLAT_SLOT_TYPE_U64)) {
            const FlatValue *value = &vars[vi];
            if (value->tag == VAL_LIST) {
                int i, length = 0;
                if (flat_list_len(coll, value->u.coll_id, &length) != 0) return 1;
                for (i = 0; i < length; ++i) {
                    FlatValue item;
                    if (flat_list_get(coll, value->u.coll_id, i, &item) != 0 ||
                        !calc_ir_integer_exact_f64(&item)) {
                        inexact = 1;
                        break;
                    }
                }
            } else {
                inexact = !calc_ir_integer_exact_f64(value);
            }
        }
    }
    if (inexact) return 1;
    if (node->left >= 0 && calc_ir_subtree_has_inexact_typed_s64_u64(
            ir, node->left, vars, var_count, var_names, coll,
            var_slot_types, var_has_slot_type)) return 1;
    if (node->right >= 0 && calc_ir_subtree_has_inexact_typed_s64_u64(
            ir, node->right, vars, var_count, var_names, coll,
            var_slot_types, var_has_slot_type)) return 1;
    return 0;
}

static int calc_ir_subtree_min_index(const FlatMathGpuIr *ir, int index) {
    const FlatMathGpuIrNode *node;
    int min, left_min, right_min;

    if (!ir || index < 0) return index;
    node = flat_math_gpu_ir_node(ir, (size_t)index);
    if (!node) return index;
    min = index;
    if (node->left >= 0) {
        left_min = calc_ir_subtree_min_index(ir, node->left);
        if (left_min < min) min = left_min;
    }
    if (node->right >= 0) {
        right_min = calc_ir_subtree_min_index(ir, node->right);
        if (right_min < min) min = right_min;
    }
    return min;
}

static int calc_ir_needs_rpn_f64(const FlatMathGpuIr *ir, size_t start_index,
        size_t node_count, int root_index) {
    size_t i;
    const FlatMathGpuIrNode *root;
    if (!ir || root_index < 0 || (size_t)root_index >= node_count) return 0;
    root = flat_math_gpu_ir_node(ir, (size_t)root_index);
    if (root && root->type_kind == FLAT_SLOT_TYPE_F64) return 1;
    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (node && node->type_known && node->type_kind == FLAT_SLOT_TYPE_F64) return 1;
    }
    return 0;
}

static int calc_ir_is_comparison(FlatMathGpuIrOp op) {
    return op == FLAT_MATH_GPU_IR_LT || op == FLAT_MATH_GPU_IR_LE ||
           op == FLAT_MATH_GPU_IR_GT || op == FLAT_MATH_GPU_IR_GE ||
           op == FLAT_MATH_GPU_IR_EQ || op == FLAT_MATH_GPU_IR_NE;
}

static FlatSlotTypeKind calc_ir_binary_result_kind(
        FlatMathGpuIrOp op, const FlatMathGpuIrNode *left_node,
        const FlatMathGpuIrNode *right_node) {
    FlatSlotTypeKind left = left_node->type_kind;
    FlatSlotTypeKind right = right_node->type_kind;
    int lb = calc_ir_kind_bits(left), rb = calc_ir_kind_bits(right);
    int arithmetic = op == FLAT_MATH_GPU_IR_ADD || op == FLAT_MATH_GPU_IR_SUB ||
                     op == FLAT_MATH_GPU_IR_MUL;
    int modulo = op == FLAT_MATH_GPU_IR_MOD || op == FLAT_MATH_GPU_IR_FLOOR_MOD;

    /* Boolean values are numeric 0/1 in math_gpu expressions. Treat them
     * as S32 for comparisons so they can be compared with typed numbers. */
    if (left == FLAT_SLOT_TYPE_B || right == FLAT_SLOT_TYPE_B) {
        if (calc_ir_is_comparison(op)) return FLAT_SLOT_TYPE_S32;
        return FLAT_SLOT_TYPE_NONE;
    }

    if ((!calc_ir_kind_is_float(left) && !lb) ||
        (!calc_ir_kind_is_float(right) && !rb))
        return FLAT_SLOT_TYPE_NONE;

    if (op == FLAT_MATH_GPU_IR_LT || op == FLAT_MATH_GPU_IR_LE ||
        op == FLAT_MATH_GPU_IR_GT || op == FLAT_MATH_GPU_IR_GE ||
        op == FLAT_MATH_GPU_IR_EQ || op == FLAT_MATH_GPU_IR_NE)
        return FLAT_SLOT_TYPE_S32;

    if (calc_ir_kind_is_float(left) || calc_ir_kind_is_float(right)) {
        if (left == FLAT_SLOT_TYPE_F32 && right == FLAT_SLOT_TYPE_F32)
            return FLAT_SLOT_TYPE_F32;
        /* Scalar aggregate glue: count() is S64; combine with F32 reductions on host. */
        if (arithmetic && left == FLAT_SLOT_TYPE_F32 && right == FLAT_SLOT_TYPE_S64)
            return FLAT_SLOT_TYPE_F32;
        if (arithmetic && right == FLAT_SLOT_TYPE_F32 && left == FLAT_SLOT_TYPE_S64)
            return FLAT_SLOT_TYPE_F32;
        /* Preserve the established RPN behavior for exact comparison results:
         * an S32 0/1 can be combined with F32 without losing information. */
        if (left == FLAT_SLOT_TYPE_F32 && right == FLAT_SLOT_TYPE_S32 &&
            calc_ir_is_comparison(right_node->op)) return FLAT_SLOT_TYPE_F32;
        if (right == FLAT_SLOT_TYPE_F32 && left == FLAT_SLOT_TYPE_S32 &&
            calc_ir_is_comparison(left_node->op)) return FLAT_SLOT_TYPE_F32;
        return FLAT_SLOT_TYPE_F64;
    }

    if ((arithmetic || modulo) && lb && rb &&
        calc_ir_kind_is_signed(left) == calc_ir_kind_is_signed(right) &&
        calc_ir_kind_is_unsigned(left) == calc_ir_kind_is_unsigned(right)) {
        int bits = lb > rb ? lb : rb;
        if (calc_ir_kind_is_unsigned(left))
            return bits <= 8 ? FLAT_SLOT_TYPE_U8 : bits <= 16 ? FLAT_SLOT_TYPE_U16 :
                   bits <= 32 ? FLAT_SLOT_TYPE_U32 : FLAT_SLOT_TYPE_U64;
        return bits <= 8 ? FLAT_SLOT_TYPE_S8 : bits <= 16 ? FLAT_SLOT_TYPE_S16 :
               bits <= 32 ? FLAT_SLOT_TYPE_S32 : FLAT_SLOT_TYPE_S64;
    }

    /* Mixed signed/unsigned operands up to 32 bits fit exactly in S64.
     * Keep these operations on the integer GPU path. Mixed 64-bit modulo
     * also uses an exact S64 result: remainder is bounded by the signed
     * operand's magnitude, and floor-mod values outside S64 are rejected
     * by the checked evaluator/shader rather than rounded through F64. */
    if ((arithmetic || modulo) && lb && rb && lb <= 32 && rb <= 32 &&
        calc_ir_kind_is_signed(left) != calc_ir_kind_is_signed(right))
        return FLAT_SLOT_TYPE_S64;
    if (modulo && lb == 64 && rb == 64 &&
        calc_ir_kind_is_signed(left) != calc_ir_kind_is_signed(right))
        return FLAT_SLOT_TYPE_S64;

    /* DIV/POW and wider mixed signedness follow the scalar evaluator's F64 path. */
    return FLAT_SLOT_TYPE_F64;
}

/* Aggregate arguments must contain at least one list-valued variable/path.
 * Scalar operands are allowed and are broadcast by the future reduction plan. */
static int calc_ir_subtree_has_list(const FlatMathGpuIr *ir, int index,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll) {
    const FlatMathGpuIrNode *node;
    if (!ir || index < 0) return 0;
    node = flat_math_gpu_ir_node(ir, (size_t)index);
    if (!node) return 0;
    if (node->op == FLAT_MATH_GPU_IR_CALL_FILTER)
        return calc_ir_subtree_has_list(ir, node->left, vars, var_count,
            var_names, pool, coll);
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH) {
        char root[64];
        const char *tail = "";
        int vi;
        FlatValue value;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            const char *cursor;
            FlatPathErr pe = FLAT_PATH_OK;
            if (find_root(node->text, root, &tail) != 0) return 0;
            vi = flat_native_find_var(root, var_count, var_names);
            if (vi < 0) return 0;
            value = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, &value, pool, coll,
                    (FlatValue *)vars, var_count, var_names, &pe) != 0) return 0;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return 0;
            value = vars[vi];
        }
        if (value.tag == VAL_LIST) return 1;
    }
    if (node->left >= 0 && calc_ir_subtree_has_list(ir, node->left,
            vars, var_count, var_names, pool, coll)) return 1;
    if (node->right >= 0 && calc_ir_subtree_has_list(ir, node->right,
            vars, var_count, var_names, pool, coll)) return 1;
    return 0;
}

/* Validate list lengths within one aggregate argument only. Scalars broadcast;
 * independent aggregate calls intentionally get independent length domains. */
static FlatMathGpuCalcErr calc_ir_aggregate_lengths(const FlatMathGpuIr *ir, int index,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
        int *length) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    if (!node) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (calc_ir_op_is_aggregate_call(node->op))
        return FLAT_MATH_GPU_CALC_TYPE; /* nested reductions are not in v1 */
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH) {
        char root[64];
        const char *tail = "";
        int vi, n;
        FlatValue value;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            const char *cursor;
            FlatPathErr pe = FLAT_PATH_OK;
            if (find_root(node->text, root, &tail) != 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            value = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, &value, pool, coll,
                    (FlatValue *)vars, var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            value = vars[vi];
        }
        if (value.tag == VAL_LIST) {
            if (!var_has_slot_type || !var_slot_types || !var_has_slot_type[vi] ||
                !var_slot_types[vi].list_slot || var_slot_types[vi].list_rank != 1 ||
                (!flat_slot_type_is_numeric(&var_slot_types[vi]) &&
                 var_slot_types[vi].kind != FLAT_SLOT_TYPE_B))
                return FLAT_MATH_GPU_CALC_TYPE_STRICT;
            if (flat_list_len(coll, value.u.coll_id, &n) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
            if (*length < 0) *length = n;
            else if (*length != n) return FLAT_MATH_GPU_CALC_TYPE;
        } else if (value.tag != VAL_NUMBER && value.tag != VAL_BOOL) {
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->left >= 0) {
        FlatMathGpuCalcErr e = calc_ir_aggregate_lengths(ir, node->left, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type, length);
        if (e != FLAT_MATH_GPU_CALC_OK) return e;
    }
    if (node->right >= 0) {
        FlatMathGpuCalcErr e = calc_ir_aggregate_lengths(ir, node->right, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type, length);
        if (e != FLAT_MATH_GPU_CALC_OK) return e;
    }
    return FLAT_MATH_GPU_CALC_OK;
}

static int calc_ir_has_aggregate(const FlatMathGpuIr *ir) {
    size_t i;
    for (i = 0; i < flat_math_gpu_ir_node_count(ir); ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (node && calc_ir_op_is_aggregate_call(node->op)) return 1;
    }
    return 0;
}

/* Resolve every IR node from declarations and scalar values. This is O(nodes),
 * independent of list length; typed-list declarations are authoritative. */
static int calc_ir_try_narrow_scalar_node_to_kind(
        FlatMathGpuIr *ir, size_t index, const FlatValue *vars, int var_count,
        const char (*var_names)[64], const uint8_t *var_has_slot_type,
        FlatSlotTypeKind target_kind) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, index);
    FlatValue coerced;
    char panic[64];
    const FlatValue *src = NULL;

    if (!node || !vars || !var_names) return -1;
    if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
        if (node->type_explicit) return -1;
        src = &node->number_value;
    } else if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
        int vi = flat_native_find_var(node->text, var_count, var_names);
        if (vi < 0 || (var_has_slot_type && var_has_slot_type[vi])) return -1;
        if (vars[vi].tag != VAL_NUMBER) return -1;
        src = &vars[vi];
    } else {
        return -1;
    }
    /* Narrow only through the language's exact slot conversion rules. This
     * preserves implicit scalar/list arithmetic without changing explicit
     * F64 declarations or accepting truncation/precision loss. */
    if (flat_number_coerce_for_slot(src, target_kind, &coerced,
            panic, sizeof panic) != 0)
        return -1;
    return flat_math_gpu_ir_set_node_type(ir, index, target_kind);
}

static FlatMathGpuCalcErr calc_ir_resolve_types(
        FlatMathGpuIr *ir, const FlatValue *vars, int var_count,
        const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
        int lossy, char *type_panic, size_t type_panic_sz) {
    size_t i;
    for (i = 0; i < flat_math_gpu_ir_node_count(ir); ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        FlatSlotTypeKind kind = FLAT_SLOT_TYPE_NONE;
        if (!node) return FLAT_MATH_GPU_CALC_SYNTAX;

        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            kind = node->type_kind;
        } else if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
                   node->op == FLAT_MATH_GPU_IR_PATH) {
            char root[64];
            const char *tail = "";
            int vi;
            FlatValue resolved;
            if (node->op == FLAT_MATH_GPU_IR_PATH) {
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor;
                if (find_root(node->text, root, &tail) != 0)
                    return FLAT_MATH_GPU_CALC_SYNTAX;
                vi = flat_native_find_var(root, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
                cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, pool, coll,
                        (FlatValue *)vars, var_count, var_names, &pe) != 0)
                    return FLAT_MATH_GPU_CALC_TYPE;
            } else {
                vi = flat_native_find_var(node->text, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
            }
            if (resolved.tag == VAL_LIST) {
                const FlatSlotType *decl = var_has_slot_type && var_slot_types &&
                    var_has_slot_type[vi] ? &var_slot_types[vi] : NULL;
                if (!decl || !decl->list_slot || decl->list_rank != 1 ||
                    (!flat_slot_type_is_numeric(decl) && decl->kind != FLAT_SLOT_TYPE_B)) {
                    if (type_panic && type_panic_sz)
                        snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
                    return FLAT_MATH_GPU_CALC_TYPE_STRICT;
                }
                kind = decl->kind;
            } else if (node->op == FLAT_MATH_GPU_IR_PATH) {
                /* A path may select a scalar field from a schema/object; its
                 * runtime value, not the root object's declaration, is typed. */
                kind = calc_ir_kind_from_value(&resolved);
            } else if (var_has_slot_type && var_slot_types && var_has_slot_type[vi]) {
                kind = var_slot_types[vi].kind;
            } else if (resolved.tag == VAL_NUMBER || resolved.tag == VAL_BOOL) {
                kind = calc_ir_scalar_kind_untyped(&resolved);
            } else {
                kind = calc_ir_kind_from_value(&resolved);
            }
        } else if (calc_ir_op_is_filter(node->op)) {
            const FlatMathGpuIrNode *cond, *value;
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            cond = flat_math_gpu_ir_node(ir, (size_t)node->left);
            value = flat_math_gpu_ir_node(ir, (size_t)node->right);
            if (!cond || !value || !cond->type_known || !value->type_known)
                return FLAT_MATH_GPU_CALC_TYPE;
            if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                    var_names, pool, coll))
                return FLAT_MATH_GPU_CALC_TYPE;
            {
                int domain_length = -1;
                FlatMathGpuCalcErr length_err = calc_ir_aggregate_lengths(ir, (int)i,
                    vars, var_count, var_names, pool, coll, var_slot_types,
                    var_has_slot_type, &domain_length);
                if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
                (void)domain_length;
            }
            kind = value->type_kind;
            if (kind != FLAT_SLOT_TYPE_F32)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else if (calc_ir_op_is_aggregate_call(node->op)) {
            const FlatMathGpuIrNode *argument;
            if (node->left < 0 || node->right >= 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            argument = flat_math_gpu_ir_node(ir, (size_t)node->left);
            if (!argument || !argument->type_known)
                return FLAT_MATH_GPU_CALC_TYPE;
            if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                    var_names, pool, coll))
                return FLAT_MATH_GPU_CALC_TYPE;
            {
                int aggregate_length = -1;
                FlatMathGpuCalcErr length_err = calc_ir_aggregate_lengths(ir, node->left,
                    vars, var_count, var_names, pool, coll, var_slot_types,
                    var_has_slot_type, &aggregate_length);
                if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
                if (aggregate_length == 0 &&
                    !calc_ir_op_allows_empty_aggregate_list(node->op))
                    return FLAT_MATH_GPU_CALC_RANGE;
            }
            if (node->op == FLAT_MATH_GPU_IR_CALL_COUNT)
                kind = FLAT_SLOT_TYPE_S64;
            else {
                kind = argument->type_kind;
                if (kind == FLAT_SLOT_TYPE_B ||
                    (!calc_ir_kind_is_float(kind) && !calc_ir_kind_bits(kind)))
                    return FLAT_MATH_GPU_CALC_TYPE;
            }
        } else if (node->op == FLAT_MATH_GPU_IR_POS ||
                   node->op == FLAT_MATH_GPU_IR_NEG) {
            const FlatMathGpuIrNode *child;
            if (node->left < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
            child = flat_math_gpu_ir_node(ir, (size_t)node->left);
            if (!child || !child->type_known) return FLAT_MATH_GPU_CALC_TYPE;
            kind = child->type_kind;
            if (kind == FLAT_SLOT_TYPE_B ||
                (!calc_ir_kind_is_float(kind) && !calc_ir_kind_bits(kind)))
                return FLAT_MATH_GPU_CALC_TYPE;
            if (node->op == FLAT_MATH_GPU_IR_NEG && calc_ir_kind_is_unsigned(kind))
                kind = FLAT_SLOT_TYPE_S64;
        } else {
            const FlatMathGpuIrNode *left, *right;
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            if (!left || !right || !left->type_known || !right->type_known)
                return FLAT_MATH_GPU_CALC_TYPE;
            /* Unsuffixed whole-number literals are contextually narrowed to a
             * typed integer operand only when the conversion is exact. This
             * preserves established expressions such as `s32_list + 2` while
             * keeping explicit `2:s64` distinct and rejecting out-of-range
             * constants rather than truncating them. */
            if (left->op == FLAT_MATH_GPU_IR_NUMBER && !left->type_explicit &&
                left->type_kind == FLAT_SLOT_TYPE_F64 &&
                (right->type_kind == FLAT_SLOT_TYPE_F32 ||
                 (calc_ir_kind_bits(right->type_kind) > 0 &&
                  calc_ir_kind_bits(right->type_kind) <= 32))) {
                if (flat_math_gpu_ir_coerce_unsuffixed_integer(
                        ir, (size_t)node->left, right->type_kind) == 0)
                    left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            }
            if (right->op == FLAT_MATH_GPU_IR_NUMBER && !right->type_explicit &&
                right->type_kind == FLAT_SLOT_TYPE_F64 &&
                (left->type_kind == FLAT_SLOT_TYPE_F32 ||
                 (calc_ir_kind_bits(left->type_kind) > 0 &&
                  calc_ir_kind_bits(left->type_kind) <= 32))) {
                if (flat_math_gpu_ir_coerce_unsuffixed_integer(
                        ir, (size_t)node->right, left->type_kind) == 0)
                    right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            }
            if (left->type_kind == FLAT_SLOT_TYPE_F32 &&
                right->type_kind == FLAT_SLOT_TYPE_F64 &&
                !calc_ir_subtree_has_list(ir, node->right, vars, var_count,
                    var_names, pool, coll) &&
                calc_ir_try_narrow_scalar_node_to_kind(ir, (size_t)node->right, vars,
                    var_count, var_names, var_has_slot_type, FLAT_SLOT_TYPE_F32) == 0)
                right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            if (right->type_kind == FLAT_SLOT_TYPE_F32 &&
                left->type_kind == FLAT_SLOT_TYPE_F64 &&
                !calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                    var_names, pool, coll) &&
                calc_ir_try_narrow_scalar_node_to_kind(ir, (size_t)node->left, vars,
                    var_count, var_names, var_has_slot_type, FLAT_SLOT_TYPE_F32) == 0)
                left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            /* An implicit scalar may retain F64 storage at runtime even when
             * it is an exact integer. Match the historical typed-list rule:
             * narrow it to the other operand's <=32-bit integer kind only
             * when the ordinary slot coercion proves the conversion exact. */
            if (left->type_kind == FLAT_SLOT_TYPE_F64 &&
                calc_ir_kind_bits(right->type_kind) > 0 &&
                calc_ir_kind_bits(right->type_kind) <= 32 &&
                !calc_ir_kind_is_float(right->type_kind) &&
                !calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                    var_names, pool, coll) &&
                calc_ir_try_narrow_scalar_node_to_kind(ir, (size_t)node->left, vars,
                    var_count, var_names, var_has_slot_type, right->type_kind) == 0)
                left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            if (right->type_kind == FLAT_SLOT_TYPE_F64 &&
                calc_ir_kind_bits(left->type_kind) > 0 &&
                calc_ir_kind_bits(left->type_kind) <= 32 &&
                !calc_ir_kind_is_float(left->type_kind) &&
                !calc_ir_subtree_has_list(ir, node->right, vars, var_count,
                    var_names, pool, coll) &&
                calc_ir_try_narrow_scalar_node_to_kind(ir, (size_t)node->right, vars,
                    var_count, var_names, var_has_slot_type, left->type_kind) == 0)
                right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            kind = calc_ir_binary_result_kind(node->op, left, right);
            if (kind == FLAT_SLOT_TYPE_NONE) return FLAT_MATH_GPU_CALC_TYPE;
        }
        /* Preserve Boolean leaf types in the IR. The 32-bit RPN encoder
         * already packs VAL_BOOL as 0/1, while the 64-bit encoder needs the
         * original Boolean kind to select its exact U64 comparison lane. */
        if (kind == FLAT_SLOT_TYPE_NONE ||
            (!calc_ir_kind_is_float(kind) &&
             !calc_ir_kind_bits(kind) && kind != FLAT_SLOT_TYPE_B &&
             node->op != FLAT_MATH_GPU_IR_NUMBER) ||
            flat_math_gpu_ir_set_node_type(ir, i, kind) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
    }
    {
        int root_index = flat_math_gpu_ir_root(ir);
        const FlatMathGpuIrNode *root = root_index >= 0 ?
            flat_math_gpu_ir_node(ir, (size_t)root_index) : NULL;
        if (!lossy && root && root->type_kind == FLAT_SLOT_TYPE_F64 &&
            calc_ir_subtree_has_inexact_typed_s64_u64(
                ir, root_index, vars, var_count, var_names, coll,
                var_slot_types, var_has_slot_type))
            return FLAT_MATH_GPU_CALC_TYPE;
    }
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_list_length(const FlatMathGpuIr *ir,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
        int *out_len, char *type_panic, size_t type_panic_sz) {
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
        if (resolved.tag == VAL_NUMBER || resolved.tag == VAL_BOOL) continue;
        if (resolved.tag != VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
        /* The VM enforces explicit list contracts on assignment and mutation.
         * Trust that metadata rather than scanning the list elements here. */
        if (!var_has_slot_type || !var_slot_types || !var_has_slot_type[vi] ||
            !var_slot_types[vi].list_slot || var_slot_types[vi].list_rank != 1 ||
            (!flat_slot_type_is_numeric(&var_slot_types[vi]) &&
             var_slot_types[vi].kind != FLAT_SLOT_TYPE_B)) {
            if (type_panic && type_panic_sz > 0)
                snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
            return FLAT_MATH_GPU_CALC_TYPE_STRICT;
        }
        if (flat_list_len(coll, resolved.u.coll_id, &n) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (length < 0) length = n;
        else if (length != n) return FLAT_MATH_GPU_CALC_TYPE;
    }
    if (length < 0) return FLAT_MATH_GPU_CALC_TYPE;
    *out_len = length;
    return FLAT_MATH_GPU_CALC_OK;
}

/* List expressions are validated structurally on the CPU. Numeric evaluation and
 * value-dependent errors are handled by the selected GPU shader in the same
 * dispatch that produces the result buffer. */

/* GPU implementation supports direct signed 8/16/32-bit add/subtract/multiply nodes. */
static int calc_try_gpu_s32_ir(
    const FlatMathGpuIr *ir, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    FlatValue *out) {
    const FlatMathGpuIrNode *root, *left, *right;
    int ai, bi = -1, length_a, length_b, i;
    int right_is_scalar = 0;
    int left_is_scalar = 0;
    int list_is_left = 1;
    FlatNumStor storage = FLAT_NUM_STOR_F64;
    FlatSlotTypeKind slot_kind = FLAT_SLOT_TYPE_S32;
    uint32_t width = 32, is_unsigned = 0;
    uint32_t words_per_element = 1;
    uint32_t operation;
    struct { uint32_t count; uint32_t operation; uint32_t width; uint32_t is_unsigned; uint32_t is_float; } params;
    uint32_t *a = NULL, *b = NULL, *result = NULL;
    FlatValue *items = NULL;
    uint32_t list_id, count;
    int32_t gpu_status = 0;
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *buffers[4] = { NULL, NULL, NULL, NULL };
    FlatMathGpuDeviceInfo device_info;
    char error_text[256];
    FlatMathGpuStatus status;
    int handled = -1;

    if (!ir || !vars || !var_names || !pool || !coll || !out) return 0;
    root = flat_math_gpu_ir_node(ir, (size_t)flat_math_gpu_ir_root(ir));
    if (!root) return 0;
    if (!root->type_known || root->type_kind == FLAT_SLOT_TYPE_F64)
        return 0;
    if (root->op == FLAT_MATH_GPU_IR_ADD) operation = 0;
    else if (root->op == FLAT_MATH_GPU_IR_SUB) operation = 1;
    else if (root->op == FLAT_MATH_GPU_IR_MUL) operation = 2;
    else return 0;
    left = flat_math_gpu_ir_node(ir, (size_t)root->left);
    right = flat_math_gpu_ir_node(ir, (size_t)root->right);
    if (!left || !right) return 0;
    if (left->op == FLAT_MATH_GPU_IR_VARIABLE) {
        ai = flat_native_find_var(left->text, var_count, var_names);
        if (ai < 0 || vars[ai].tag != VAL_LIST) return 0;
        if (flat_list_len(coll, vars[ai].u.coll_id, &length_a) != 0 || length_a <= 0)
            return 0;
        if (right->op == FLAT_MATH_GPU_IR_VARIABLE) {
            bi = flat_native_find_var(right->text, var_count, var_names);
            if (bi < 0 || vars[bi].tag != VAL_LIST) return 0;
            if (flat_list_len(coll, vars[bi].u.coll_id, &length_b) != 0 ||
                length_a != length_b) return 0;
        } else if (right->op == FLAT_MATH_GPU_IR_NUMBER) {
            if (right->number_value.tag != VAL_NUMBER) return 0;
            right_is_scalar = 1;
        } else {
            return 0;
        }
    } else if (left->op == FLAT_MATH_GPU_IR_NUMBER &&
               right->op == FLAT_MATH_GPU_IR_VARIABLE) {
        if (left->number_value.tag != VAL_NUMBER) return 0;
        bi = flat_native_find_var(right->text, var_count, var_names);
        if (bi < 0 || vars[bi].tag != VAL_LIST) return 0;
        if (flat_list_len(coll, vars[bi].u.coll_id, &length_a) != 0 || length_a <= 0)
            return 0;
        left_is_scalar = 1;
        list_is_left = 0;
    } else {
        return 0;
    }
    if ((uint64_t)length_a > UINT32_MAX ||
        (size_t)length_a > SIZE_MAX / (2u * sizeof(*a))) return -1;
    params.count = (uint32_t)length_a;
    params.operation = operation;
    params.width = 32;
    params.is_float = 0;

    a = (uint32_t *)malloc((size_t)length_a * 2u * sizeof(*a));
    b = (uint32_t *)malloc((size_t)length_a * 2u * sizeof(*b));
    result = (uint32_t *)malloc((size_t)length_a * 2u * sizeof(*result));
    items = (FlatValue *)calloc((size_t)length_a, sizeof(*items));
    if (!a || !b || !result || !items) goto cleanup;

    /* Validate input representation only. Arithmetic and overflow detection
     * are performed by the Vulkan compute shader. */
    for (i = 0; i < length_a; ++i) {
        FlatValue av, bv;
        if (list_is_left) {
            if (flat_list_get(coll, vars[ai].u.coll_id, i, &av) != 0) {
                handled = 0;
                goto cleanup;
            }
            if (right_is_scalar) bv = right->number_value;
            else if (flat_list_get(coll, vars[bi].u.coll_id, i, &bv) != 0) {
                handled = 0;
                goto cleanup;
            }
        } else {
            av = left->number_value;
            if (flat_list_get(coll, vars[bi].u.coll_id, i, &bv) != 0) {
                handled = 0;
                goto cleanup;
            }
        }
        if (av.tag != VAL_NUMBER || bv.tag != VAL_NUMBER) {
            handled = 0;
            goto cleanup;
        }
        if (i == 0) {
            /* The list operand defines the result storage.  In particular,
             * for a scalar-left expression such as `10 - values`, `av` is
             * the scalar literal (normally F64) while `bv` is the typed
             * list element (for example S32). */
            storage = flat_number_stor(list_is_left ? &av : &bv);
            switch (storage) {
            case FLAT_NUM_STOR_S8: width = 8; slot_kind = FLAT_SLOT_TYPE_S8; break;
            case FLAT_NUM_STOR_S16: width = 16; slot_kind = FLAT_SLOT_TYPE_S16; break;
            case FLAT_NUM_STOR_S32: width = 32; slot_kind = FLAT_SLOT_TYPE_S32; break;
            case FLAT_NUM_STOR_F32: width = 32; slot_kind = FLAT_SLOT_TYPE_F32; params.is_float = 1; break;
            case FLAT_NUM_STOR_F64: width = 64; slot_kind = FLAT_SLOT_TYPE_F64; params.is_float = 1; break;
            case FLAT_NUM_STOR_U8: width = 8; is_unsigned = 1; slot_kind = FLAT_SLOT_TYPE_U8; break;
            case FLAT_NUM_STOR_U16: width = 16; is_unsigned = 1; slot_kind = FLAT_SLOT_TYPE_U16; break;
            case FLAT_NUM_STOR_U32: width = 32; is_unsigned = 1; slot_kind = FLAT_SLOT_TYPE_U32; break;
            case FLAT_NUM_STOR_S64: width = 64; slot_kind = FLAT_SLOT_TYPE_S64; break;
            case FLAT_NUM_STOR_U64: width = 64; is_unsigned = 1; slot_kind = FLAT_SLOT_TYPE_U64; break;
            default: handled = 0; goto cleanup;
            }
        }
        if (left_is_scalar) {
            FlatValue converted;
            char panic[64];
            if (flat_number_coerce_for_slot(&av, flat_number_stor_to_slot_kind(storage),
                    &converted, panic, sizeof panic) != 0) {
                handled = 0;
                goto cleanup;
            }
            av = converted;
        }
        if (right_is_scalar) {
            FlatValue converted;
            char panic[64];
            if (flat_number_coerce_for_slot(&bv, flat_number_stor_to_slot_kind(storage),
                    &converted, panic, sizeof panic) != 0) {
                handled = 0;
                goto cleanup;
            }
            bv = converted;
        }
        if (flat_number_stor(&av) != storage || flat_number_stor(&bv) != storage) {
            handled = 0;
            goto cleanup;
        }
        if (params.is_float && width == 64u) {
            words_per_element = 2;
            memcpy(&a[i * 2], &av.u.number.payload.f64, sizeof(uint64_t));
            memcpy(&b[i * 2], &bv.u.number.payload.f64, sizeof(uint64_t));
        } else if (width == 64u) {
            words_per_element = 2;
            a[i * 2] = (uint32_t)av.u.number.payload.u64;
            a[i * 2 + 1] = (uint32_t)(av.u.number.payload.u64 >> 32);
            b[i * 2] = (uint32_t)bv.u.number.payload.u64;
            b[i * 2 + 1] = (uint32_t)(bv.u.number.payload.u64 >> 32);
        } else if (params.is_float) {
            memcpy(&a[i], &av.u.number.payload.f32, sizeof(uint32_t));
            memcpy(&b[i], &bv.u.number.payload.f32, sizeof(uint32_t));
        } else if (is_unsigned) {
            a[i] = (uint32_t)av.u.number.payload.u64;
            b[i] = (uint32_t)bv.u.number.payload.u64;
        } else {
            a[i] = (uint32_t)(int32_t)av.u.number.payload.i64;
            b[i] = (uint32_t)(int32_t)bv.u.number.payload.i64;
        }
    }

    params.width = width;
    params.is_unsigned = is_unsigned;
    count = (uint32_t)length_a;
    status = flat_math_gpu_runtime_create(&runtime, &device_info,
                                          error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    if (storage == FLAT_NUM_STOR_F64) {
        if (!flat_math_gpu_runtime_supports_float64(runtime)) {
            handled = 0;
            goto cleanup;
        }
        status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_f64_spv,
            flat_math_gpu_f64_spv_size, 4u, 0u, &pipeline, error_text, sizeof error_text);
    } else {
        status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_add_s32_spv,
            flat_math_gpu_add_s32_spv_size, 4u, 0u, &pipeline, error_text, sizeof error_text);
    }
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    for (i = 0; i < 4; ++i) {
        uint64_t words = (uint64_t)length_a * words_per_element;
        uint64_t bytes = i == 3 ? sizeof(params) :
            (words + (i == 2 ? words_per_element : 0u)) * sizeof(uint32_t);
        status = flat_math_gpu_buffer_create(runtime, bytes,
            FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[i], error_text, sizeof error_text);
        if (status != FLAT_MATH_GPU_OK) goto cleanup;
    }
    if (flat_math_gpu_buffer_write(buffers[0], 0, a,
            (uint64_t)length_a * words_per_element * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[1], 0, b,
            (uint64_t)length_a * words_per_element * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[2], (uint64_t)length_a * words_per_element * sizeof(uint32_t),
            &gpu_status, sizeof gpu_status, error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[3], 0, &params, sizeof params,
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK) goto cleanup;
    if (flat_math_gpu_dispatch(pipeline, buffers, 4u,
            (count + 63u) / 64u, 1u, 1u, NULL, 0u,
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup;
    if (flat_math_gpu_buffer_read(buffers[2], 0, result,
            (uint64_t)length_a * words_per_element * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_read(buffers[2], (uint64_t)length_a * words_per_element * sizeof(uint32_t),
            &gpu_status, sizeof gpu_status, error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup;
    if (gpu_status != 0) goto cleanup;
    for (i = 0; i < length_a; ++i) {
        uint64_t raw = width == 64u ?
            ((uint64_t)result[i * 2 + 1] << 32) | (uint64_t)result[i * 2] :
            (uint64_t)result[i];
        if (params.is_float && width == 64u) {
            double d;
            memcpy(&d, &result[i * 2], sizeof d);
            flat_number_set_decimal_f64(&items[i], d);
        } else if (params.is_float) {
            float f;
            memcpy(&f, &result[i], sizeof f);
            flat_number_set_decimal_f32(&items[i], f);
        } else {
            int64_t signed_raw;
            if (is_unsigned) {
                signed_raw = 0;
            } else if (width == 64u) {
                signed_raw = (int64_t)raw;
            } else {
                /* The shader stores <=32-bit signed results as a uint32
                 * two's-complement word. Sign-extend before constructing
                 * the FlatL numeric value. */
                signed_raw = (int64_t)(int32_t)result[i];
            }
            if (flat_number_set_for_slot_kind(&items[i], slot_kind,
                    is_unsigned ? raw : 0u, signed_raw, 0.0) != 0)
                goto cleanup;
        }
    }
    if (flat_list_build(coll, pool, items, length_a, &list_id) != 0) goto cleanup;
    flat_value_set_list(out, list_id);
    handled = 1;

cleanup:
    if (runtime) flat_math_gpu_runtime_destroy(runtime);
    free(a); free(b); free(result); free(items);
    return handled;
}

/* Typed 32-bit RPN execution. Narrow signed/unsigned values are carried in
 * 32-bit words with explicit kind metadata; the shader checks each operation
 * against the declared result width. F32 arithmetic remains on the direct
 * typed binary path; S64/U64 nested expressions use calc_try_gpu_rpn64(). */
static int calc_ir_rpn_kind_supported(FlatSlotTypeKind kind) {
    return kind == FLAT_SLOT_TYPE_S8 || kind == FLAT_SLOT_TYPE_S16 ||
           kind == FLAT_SLOT_TYPE_S32 || kind == FLAT_SLOT_TYPE_U8 ||
           kind == FLAT_SLOT_TYPE_U16 || kind == FLAT_SLOT_TYPE_U32 ||
           kind == FLAT_SLOT_TYPE_F32 || kind == FLAT_SLOT_TYPE_B;
}

static int calc_ir_value_to_u32(const FlatValue *value, FlatSlotTypeKind kind,
                                uint32_t *raw) {
    FlatValue coerced;
    const FlatValue *use = value;
    if (!value || !raw) return -1;
    if (kind == FLAT_SLOT_TYPE_B || kind == FLAT_SLOT_TYPE_S32) {
        if (value->tag == VAL_BOOL) {
            *raw = value->u.boolean ? 1u : 0u;
            return 0;
        }
        if (kind == FLAT_SLOT_TYPE_B) return -1;
    }
    if (value->tag != VAL_NUMBER) return -1;
    if (flat_number_stor_to_slot_kind(flat_number_stor(value)) != kind) {
        char panic[64];
        if (flat_number_coerce_for_slot(value, kind, &coerced, panic, sizeof panic) != 0)
            return -1;
        use = &coerced;
    }
    if (kind == FLAT_SLOT_TYPE_F32) {
        float f = (float)flat_number_as_f64(use);
        memcpy(raw, &f, sizeof f);
        return isfinite(f) ? 0 : -1;
    }
    if (kind == FLAT_SLOT_TYPE_U8 || kind == FLAT_SLOT_TYPE_U16 ||
        kind == FLAT_SLOT_TYPE_U32) {
        *raw = (uint32_t)use->u.number.payload.u64;
        return 0;
    }
    if (kind == FLAT_SLOT_TYPE_S8 || kind == FLAT_SLOT_TYPE_S16 ||
        kind == FLAT_SLOT_TYPE_S32) {
        *raw = (uint32_t)(int32_t)use->u.number.payload.i64;
        return 0;
    }
    return -1;
}

static FlatSlotTypeKind calc_ir_rpn64_kind(FlatSlotTypeKind kind) {
    /* Narrow integers are widened exactly to S64. This also gives mixed
     * S16/U16 and S32/U32 arithmetic one common shader operand kind. */
    if (kind == FLAT_SLOT_TYPE_B) return FLAT_SLOT_TYPE_U64;
    if (kind == FLAT_SLOT_TYPE_S8 || kind == FLAT_SLOT_TYPE_S16 ||
        kind == FLAT_SLOT_TYPE_S32 || kind == FLAT_SLOT_TYPE_U8 ||
        kind == FLAT_SLOT_TYPE_U16 || kind == FLAT_SLOT_TYPE_U32)
        return FLAT_SLOT_TYPE_S64;
    return kind;
}

static int calc_ir_value_to_u64(const FlatValue *value, FlatSlotTypeKind source_kind,
                                FlatSlotTypeKind encoded_kind, uint64_t *raw) {
    FlatSlotTypeKind actual;
    if (!value || !raw) return -1;
    if (value->tag == VAL_BOOL && source_kind == FLAT_SLOT_TYPE_B &&
        encoded_kind == FLAT_SLOT_TYPE_U64) {
        *raw = value->u.boolean ? UINT64_C(1) : UINT64_C(0);
        return 0;
    }
    if (value->tag != VAL_NUMBER) return -1;
    actual = flat_number_stor_to_slot_kind(flat_number_stor(value));
    if (actual != source_kind) return -1;
    if (encoded_kind == FLAT_SLOT_TYPE_S64) {
        if (source_kind == FLAT_SLOT_TYPE_S8 || source_kind == FLAT_SLOT_TYPE_S16 ||
            source_kind == FLAT_SLOT_TYPE_S32 || source_kind == FLAT_SLOT_TYPE_S64) {
            *raw = (uint64_t)value->u.number.payload.i64;
            return 0;
        }
        if (source_kind == FLAT_SLOT_TYPE_U8 || source_kind == FLAT_SLOT_TYPE_U16 ||
            source_kind == FLAT_SLOT_TYPE_U32) {
            *raw = value->u.number.payload.u64;
            return 0;
        }
    }
    if (encoded_kind == FLAT_SLOT_TYPE_U64 &&
        (source_kind == FLAT_SLOT_TYPE_U64 || source_kind == FLAT_SLOT_TYPE_U32)) {
        *raw = value->u.number.payload.u64;
        return 0;
    }
    if (encoded_kind == FLAT_SLOT_TYPE_S64 && source_kind == FLAT_SLOT_TYPE_S64) {
        *raw = (uint64_t)value->u.number.payload.i64;
        return 0;
    }
    return -1;
}

/* The 64-bit RPN shader uses native shaderInt64, which is enabled only when
 * the selected Vulkan device advertises that feature. Values remain exact. */
static int calc_try_gpu_rpn64(
    const FlatMathGpuIr *ir, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    FlatValue *out, int root_override) {
    enum {
        GPU_IR_CONST_I = 1, GPU_IR_CONST_F = 2,
        GPU_IR_LIST_I = 3, GPU_IR_LIST_F = 4,
        GPU_IR_NEG = 5, GPU_IR_ADD = 6, GPU_IR_SUB = 7,
        GPU_IR_MUL = 8, GPU_IR_MOD = 9,
        GPU_IR_LT = 10, GPU_IR_LE = 11, GPU_IR_GT = 12,
        GPU_IR_GE = 13, GPU_IR_EQ = 14, GPU_IR_NE = 15,
        GPU_IR_FLOOR_MOD = 16
    };
    size_t node_count, i, input_count = 0, instruction_count = 0;
    uint32_t *input = NULL, *program = NULL, *result = NULL;
    FlatValue *items = NULL;
    uint32_t list_id = 0;
    uint32_t *code;
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *buffers[4] = { NULL, NULL, NULL, NULL };
    FlatMathGpuDeviceInfo device_info;
    char error_text[256];
    FlatMathGpuStatus status;
    int length = -1, handled = 0, root_index;
    FlatSlotTypeKind result_kind;
    uint32_t count;
    size_t start_index = 0;

    if (!ir || !vars || !var_names || !pool || !coll || !out) return 0;
    node_count = flat_math_gpu_ir_node_count(ir);
    if (root_override >= 0) {
        if ((size_t)root_override >= node_count) return 0;
        root_index = root_override;
        node_count = (size_t)root_override + 1u;
        start_index = (size_t)calc_ir_subtree_min_index(ir, root_index);
        if ((size_t)root_index < start_index) return 0;
    } else {
        root_index = flat_math_gpu_ir_root(ir);
    }
    if (node_count == 0 || node_count > 120u) return 0;
    if (root_index < 0 || (size_t)root_index >= flat_math_gpu_ir_node_count(ir)) return 0;

    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (!node || !node->type_known) return 0;
        if (calc_ir_rpn64_kind(node->type_kind) != FLAT_SLOT_TYPE_S64 &&
            calc_ir_rpn64_kind(node->type_kind) != FLAT_SLOT_TYPE_U64 &&
            node->type_kind != FLAT_SLOT_TYPE_S32 &&
            node->type_kind != FLAT_SLOT_TYPE_B) return 0;
        switch (node->op) {
        case FLAT_MATH_GPU_IR_NUMBER:
        case FLAT_MATH_GPU_IR_POS:
        case FLAT_MATH_GPU_IR_NEG:
        case FLAT_MATH_GPU_IR_ADD:
        case FLAT_MATH_GPU_IR_SUB:
        case FLAT_MATH_GPU_IR_MUL:
        case FLAT_MATH_GPU_IR_MOD:
        case FLAT_MATH_GPU_IR_FLOOR_MOD:
        case FLAT_MATH_GPU_IR_LT:
        case FLAT_MATH_GPU_IR_LE:
        case FLAT_MATH_GPU_IR_GT:
        case FLAT_MATH_GPU_IR_GE:
        case FLAT_MATH_GPU_IR_EQ:
        case FLAT_MATH_GPU_IR_NE:
            break;
        case FLAT_MATH_GPU_IR_VARIABLE: {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return 0;
            if (vars[vi].tag == VAL_LIST) {
                int n;
                if (flat_list_len(coll, vars[vi].u.coll_id, &n) != 0 || n <= 0)
                    return 0;
                if (length < 0) length = n;
                else if (length != n) return 0;
                if ((size_t)n > SIZE_MAX - input_count) return -1;
                input_count += (size_t)n;
            } else if (vars[vi].tag != VAL_NUMBER) return 0;
            break;
        }
        default:
            return 0;
        }
        if (node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
            const FlatMathGpuIrNode *child;
            if (node->left < 0 || (size_t)node->left >= i) return 0;
            child = flat_math_gpu_ir_node(ir, (size_t)node->left);
            if (!child || (node->op == FLAT_MATH_GPU_IR_NEG &&
                ((child->type_kind != FLAT_SLOT_TYPE_S64 &&
                  child->type_kind != FLAT_SLOT_TYPE_U64 &&
                  child->type_kind != FLAT_SLOT_TYPE_U32) ||
                 node->type_kind != FLAT_SLOT_TYPE_S64))) return 0;
        } else if (node->op == FLAT_MATH_GPU_IR_ADD ||
                   node->op == FLAT_MATH_GPU_IR_SUB ||
                   node->op == FLAT_MATH_GPU_IR_MUL ||
                   node->op == FLAT_MATH_GPU_IR_MOD ||
                   node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
                   calc_ir_is_comparison(node->op)) {
            const FlatMathGpuIrNode *left, *right;
            if (node->left < 0 || node->right < 0 ||
                (size_t)node->left >= i || (size_t)node->right >= i) return 0;
            left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            if (!left || !right) return 0;
            if (calc_ir_is_comparison(node->op)) {
                if ((calc_ir_rpn64_kind(left->type_kind) != FLAT_SLOT_TYPE_S64 &&
                     calc_ir_rpn64_kind(left->type_kind) != FLAT_SLOT_TYPE_U64) ||
                    (calc_ir_rpn64_kind(right->type_kind) != FLAT_SLOT_TYPE_S64 &&
                     calc_ir_rpn64_kind(right->type_kind) != FLAT_SLOT_TYPE_U64) ||
                    node->type_kind != FLAT_SLOT_TYPE_S32) return 0;
            } else if (node->op == FLAT_MATH_GPU_IR_MOD ||
                       node->op == FLAT_MATH_GPU_IR_FLOOR_MOD) {
                FlatSlotTypeKind lk = calc_ir_rpn64_kind(left->type_kind);
                FlatSlotTypeKind rk = calc_ir_rpn64_kind(right->type_kind);
                FlatSlotTypeKind nk = calc_ir_rpn64_kind(node->type_kind);
                if (lk != rk) {
                    if (!((lk == FLAT_SLOT_TYPE_S64 && rk == FLAT_SLOT_TYPE_U64) ||
                          (lk == FLAT_SLOT_TYPE_U64 && rk == FLAT_SLOT_TYPE_S64)) ||
                        nk != FLAT_SLOT_TYPE_S64) return 0;
                } else if (lk != nk ||
                           (nk != FLAT_SLOT_TYPE_S64 && nk != FLAT_SLOT_TYPE_U64)) return 0;
            } else {
                FlatSlotTypeKind lk = calc_ir_rpn64_kind(left->type_kind);
                FlatSlotTypeKind rk = calc_ir_rpn64_kind(right->type_kind);
                FlatSlotTypeKind nk = calc_ir_rpn64_kind(node->type_kind);
                if (lk != rk) {
                    if (!((lk == FLAT_SLOT_TYPE_S64 && rk == FLAT_SLOT_TYPE_U64) ||
                          (lk == FLAT_SLOT_TYPE_U64 && rk == FLAT_SLOT_TYPE_S64)) ||
                        nk != FLAT_SLOT_TYPE_S64 ||
                        (node->op != FLAT_MATH_GPU_IR_ADD &&
                         node->op != FLAT_MATH_GPU_IR_SUB &&
                         node->op != FLAT_MATH_GPU_IR_MUL)) return 0;
                } else if (lk != nk ||
                           (nk != FLAT_SLOT_TYPE_S64 && nk != FLAT_SLOT_TYPE_U64)) return 0;
            }
        }
    }
    if (length <= 0 || (uint64_t)length > UINT32_MAX ||
        input_count > UINT32_MAX || input_count > SIZE_MAX / (2u * sizeof(uint32_t)))
        return 0;
    {
        const FlatMathGpuIrNode *root = flat_math_gpu_ir_node(ir, (size_t)root_index);
        /* Comparison instructions produce S32 0/1 values in the typed64
         * shader. Do not widen the root result kind merely because S32
         * operands are widened when encoded as 64-bit inputs. */
        result_kind = calc_ir_is_comparison(root->op) ? FLAT_SLOT_TYPE_S32 :
            calc_ir_rpn64_kind(root->type_kind);
    }
    if (result_kind != FLAT_SLOT_TYPE_S64 && result_kind != FLAT_SLOT_TYPE_U64 &&
        result_kind != FLAT_SLOT_TYPE_S32) return 0;

    input = (uint32_t *)calloc(input_count ? input_count * 2u : 2u, sizeof(uint32_t));
    program = (uint32_t *)calloc(5u + node_count * 4u, sizeof(uint32_t));
    result = (uint32_t *)calloc(((size_t)length + 1u) * 2u, sizeof(uint32_t));
    items = (FlatValue *)calloc((size_t)length, sizeof(FlatValue));
    if (!input || !program || !result || !items) goto cleanup;

    program[0] = (uint32_t)length;
    program[1] = 0;
    program[2] = (uint32_t)input_count;
    program[3] = (uint32_t)result_kind;
    code = program + 5;
    input_count = 0;

    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        FlatSlotTypeKind encoded_kind = calc_ir_rpn64_kind(node->type_kind);
        uint32_t op = 0, arg_lo = 0, arg_hi = 0, aux;
        size_t parent_index;
        /* Preserve unsigned semantics for a U32 value consumed directly by
         * unary minus. Widening it as S64 would make the shader negate it as
         * signed and miss FlatL's unsigned-negation range rule. */
        if (node->type_kind == FLAT_SLOT_TYPE_U32) {
            for (parent_index = i + 1u; parent_index < node_count; ++parent_index) {
                const FlatMathGpuIrNode *parent = flat_math_gpu_ir_node(ir, parent_index);
                if (parent && parent->op == FLAT_MATH_GPU_IR_NEG &&
                    parent->left == (int)i) {
                    encoded_kind = FLAT_SLOT_TYPE_U64;
                    break;
                }
            }
        }
        aux = (uint32_t)encoded_kind;
        uint64_t raw = 0;
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            if (calc_ir_value_to_u64(&node->number_value, node->type_kind,
                                     encoded_kind, &raw) != 0)
                goto cleanup;
            arg_lo = (uint32_t)raw;
            arg_hi = (uint32_t)(raw >> 32);
            op = GPU_IR_CONST_I;
        } else if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            const FlatValue *value;
            if (vi < 0) goto cleanup;
            value = &vars[vi];
            if (value->tag == VAL_LIST) {
                int n, j;
                if (flat_list_len(coll, value->u.coll_id, &n) != 0 || n != length ||
                    input_count > UINT32_MAX) goto cleanup;
                arg_lo = (uint32_t)input_count;
                for (j = 0; j < length; ++j) {
                    FlatValue element;
                    if (flat_list_get(coll, value->u.coll_id, j, &element) != 0 ||
                        calc_ir_value_to_u64(&element, node->type_kind,
                                             encoded_kind, &raw) != 0)
                        goto cleanup;
                    input[input_count * 2u] = (uint32_t)raw;
                    input[input_count * 2u + 1u] = (uint32_t)(raw >> 32);
                    input_count++;
                }
                op = GPU_IR_LIST_I;
            } else {
                if (calc_ir_value_to_u64(value, node->type_kind,
                                         encoded_kind, &raw) != 0)
                    goto cleanup;
                arg_lo = (uint32_t)raw;
                arg_hi = (uint32_t)(raw >> 32);
                op = GPU_IR_CONST_I;
            }
        } else if (node->op == FLAT_MATH_GPU_IR_POS) {
            continue;
        } else if (node->op == FLAT_MATH_GPU_IR_NEG) op = GPU_IR_NEG;
        else if (node->op == FLAT_MATH_GPU_IR_ADD) op = GPU_IR_ADD;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) op = GPU_IR_SUB;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) op = GPU_IR_MUL;
        else if (node->op == FLAT_MATH_GPU_IR_MOD) op = GPU_IR_MOD;
        else if (node->op == FLAT_MATH_GPU_IR_FLOOR_MOD) op = GPU_IR_FLOOR_MOD;
        else if (node->op == FLAT_MATH_GPU_IR_LT) op = GPU_IR_LT;
        else if (node->op == FLAT_MATH_GPU_IR_LE) op = GPU_IR_LE;
        else if (node->op == FLAT_MATH_GPU_IR_GT) op = GPU_IR_GT;
        else if (node->op == FLAT_MATH_GPU_IR_GE) op = GPU_IR_GE;
        else if (node->op == FLAT_MATH_GPU_IR_EQ) op = GPU_IR_EQ;
        else if (node->op == FLAT_MATH_GPU_IR_NE) op = GPU_IR_NE;
        else goto cleanup;
        code[instruction_count * 4u] = op;
        code[instruction_count * 4u + 1u] = arg_lo;
        code[instruction_count * 4u + 2u] = arg_hi;
        code[instruction_count * 4u + 3u] = aux;
        instruction_count++;
    }
    if (instruction_count == 0 || instruction_count > 120u) goto cleanup;
    program[1] = (uint32_t)instruction_count;
    count = (uint32_t)length;

    status = flat_math_gpu_runtime_create(&runtime, &device_info,
                                          error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    if (!flat_math_gpu_runtime_supports_int64(runtime)) goto cleanup;
    status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_ir_typed64_spv,
        flat_math_gpu_ir_typed64_spv_size, 4u, 0u, &pipeline, error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;

    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(input_count ? input_count : 1u) * 2u * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[0], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime, 2u * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[1], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime,
        ((uint64_t)length + 1u) * 2u * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[2], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(5u + instruction_count * 4u) * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[3], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;

    if (flat_math_gpu_buffer_write(buffers[0], 0, input,
            (uint64_t)(input_count ? input_count : 1u) * 2u * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[2], 0, result,
            ((uint64_t)length + 1u) * 2u * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[3], 0, program,
            (uint64_t)(5u + instruction_count * 4u) * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK) goto cleanup;
    if (flat_math_gpu_dispatch(pipeline, buffers, 4u,
            (count + 63u) / 64u, 1u, 1u, NULL, 0u,
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup;
    if (flat_math_gpu_buffer_read(buffers[2], 0, result,
            ((uint64_t)length + 1u) * 2u * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK) goto cleanup;
    if (result[length * 2u] != 0u) {
        handled = (result[(size_t)length * 2u] & 2u) ? -2 : -1;
        goto cleanup;
    }
    for (i = 0; i < (size_t)length; ++i) {
        uint64_t raw = ((uint64_t)result[i * 2u + 1u] << 32) | result[i * 2u];
        if (result_kind == FLAT_SLOT_TYPE_U64) {
            if (flat_number_set_for_slot_kind(&items[i], result_kind, raw, 0, 0.0) != 0)
                goto cleanup;
        } else if (result_kind == FLAT_SLOT_TYPE_S64) {
            int64_t signed_raw;
            memcpy(&signed_raw, &raw, sizeof signed_raw);
            if (flat_number_set_for_slot_kind(&items[i], result_kind, 0, signed_raw, 0.0) != 0)
                goto cleanup;
        } else if (result_kind == FLAT_SLOT_TYPE_S32) {
            if (flat_number_set_for_slot_kind(&items[i], result_kind, 0,
                    (int64_t)(int32_t)result[i * 2u], 0.0) != 0) goto cleanup;
        } else goto cleanup;
    }
    if (flat_list_build(coll, pool, items, length, &list_id) != 0) goto cleanup;
    flat_value_set_list(out, list_id);
    handled = 1;

cleanup:
    if (runtime) flat_math_gpu_runtime_destroy(runtime);
    free(input); free(program); free(result); free(items);
    return handled;
}

/* Nested expressions that promote to F64 (mixed float promotion, integer
 * division, s64/u64 lossy paths) require shaderFloat64 via the F64 RPN shader. */
static int calc_try_gpu_rpn_f64(
    const FlatMathGpuIr *ir, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    FlatValue *out, int root_override) {
    enum {
        GPU_IR_CONST = 1, GPU_IR_CONST_B = 2,
        GPU_IR_LIST = 3, GPU_IR_LIST_B = 4,
        GPU_IR_NEG = 5, GPU_IR_ADD = 6, GPU_IR_SUB = 7,
        GPU_IR_MUL = 8, GPU_IR_LT = 10, GPU_IR_LE = 11, GPU_IR_GT = 12,
        GPU_IR_GE = 13, GPU_IR_EQ = 14, GPU_IR_NE = 15, GPU_IR_DIV = 17
    };
    size_t node_count, start_index = 0, i, input_count = 0, instruction_count = 0;
    uint32_t *input = NULL, *program = NULL, *result = NULL;
    uint32_t gpu_status_word = 0;
    FlatValue *items = NULL;
    uint32_t list_id = 0;
    uint32_t *code;
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *buffers[5] = { NULL, NULL, NULL, NULL, NULL };
    FlatMathGpuDeviceInfo device_info;
    char error_text[256];
    FlatMathGpuStatus status;
    int length = -1, handled = 0, root_index;
    FlatSlotTypeKind result_kind;
    uint32_t count;
    uint32_t result_words;

    if (!ir || !vars || !var_names || !pool || !coll || !out) return 0;
    node_count = flat_math_gpu_ir_node_count(ir);
    if (root_override >= 0) {
        if ((size_t)root_override >= node_count) return 0;
        root_index = root_override;
        node_count = (size_t)root_override + 1u;
        start_index = (size_t)calc_ir_subtree_min_index(ir, root_index);
        if ((size_t)root_index < start_index) return 0;
    } else {
        root_index = flat_math_gpu_ir_root(ir);
    }
    if (node_count == 0 || node_count > 120u) return 0;
    if (root_index < 0 || (size_t)root_index >= node_count) return 0;

    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (!node || !node->type_known) return 0;
        if (node->op == FLAT_MATH_GPU_IR_POW || node->op == FLAT_MATH_GPU_IR_MOD ||
            node->op == FLAT_MATH_GPU_IR_FLOOR_MOD)
            return 0;
        switch (node->op) {
        case FLAT_MATH_GPU_IR_NUMBER:
        case FLAT_MATH_GPU_IR_POS:
        case FLAT_MATH_GPU_IR_NEG:
        case FLAT_MATH_GPU_IR_ADD:
        case FLAT_MATH_GPU_IR_SUB:
        case FLAT_MATH_GPU_IR_MUL:
        case FLAT_MATH_GPU_IR_DIV:
        case FLAT_MATH_GPU_IR_LT:
        case FLAT_MATH_GPU_IR_LE:
        case FLAT_MATH_GPU_IR_GT:
        case FLAT_MATH_GPU_IR_GE:
        case FLAT_MATH_GPU_IR_EQ:
        case FLAT_MATH_GPU_IR_NE:
            break;
        case FLAT_MATH_GPU_IR_VARIABLE: {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return 0;
            if (vars[vi].tag == VAL_LIST) {
                int n;
                if (flat_list_len(coll, vars[vi].u.coll_id, &n) != 0 || n <= 0)
                    return 0;
                if (length < 0) length = n;
                else if (length != n) return 0;
                if ((size_t)n > SIZE_MAX - input_count) return -1;
                input_count += (size_t)n;
            } else if (vars[vi].tag != VAL_NUMBER && vars[vi].tag != VAL_BOOL)
                return 0;
            break;
        }
        default:
            return 0;
        }
    }
    if (length <= 0 || (uint64_t)length > UINT32_MAX ||
        input_count > UINT32_MAX || input_count > SIZE_MAX / 2u)
        return 0;
    result_kind = flat_math_gpu_ir_node(ir, (size_t)root_index)->type_kind;
  if (result_kind == FLAT_SLOT_TYPE_B) return 0;
    result_words = (result_kind == FLAT_SLOT_TYPE_F64) ? 2u : 1u;

    input = (uint32_t *)calloc(input_count ? input_count * 2u : 2u, sizeof(uint32_t));
    program = (uint32_t *)calloc(5u + node_count * 4u, sizeof(uint32_t));
    result = (uint32_t *)calloc((size_t)length * result_words, sizeof(uint32_t));
    items = (FlatValue *)calloc((size_t)length, sizeof(FlatValue));
    if (!input || !program || !result || !items) goto cleanup_f64;

    program[0] = (uint32_t)length;
    program[2] = (uint32_t)input_count;
    program[3] = (uint32_t)result_kind;
    code = program + 5;
    input_count = 0;

    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        uint32_t op = 0, arg_lo = 0, arg_hi = 0, aux = 0;
        uint32_t pair[2];
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            if (calc_ir_value_f64_pair(&node->number_value, pair) != 0)
                goto cleanup_f64;
            arg_lo = pair[0];
            arg_hi = pair[1];
            op = GPU_IR_CONST;
        } else if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            const FlatValue *value;
            if (vi < 0) goto cleanup_f64;
            value = &vars[vi];
            if (value->tag == VAL_LIST) {
                int j;
                arg_lo = (uint32_t)input_count;
                for (j = 0; j < length; ++j) {
                    FlatValue element;
                    if (flat_list_get(coll, value->u.coll_id, j, &element) != 0 ||
                        calc_ir_value_f64_pair(&element, pair) != 0)
                        goto cleanup_f64;
                    input[input_count * 2u] = pair[0];
                    input[input_count * 2u + 1u] = pair[1];
                    input_count++;
                }
                op = GPU_IR_LIST;
            } else {
                const FlatValue *src = value;
                FlatValue bool_as_num;
                if (value->tag == VAL_BOOL) {
                    flat_number_set_whole_i64(&bool_as_num, value->u.boolean ? 1 : 0);
                    src = &bool_as_num;
                }
                if (calc_ir_value_f64_pair(src, pair) != 0) goto cleanup_f64;
                arg_lo = pair[0];
                arg_hi = pair[1];
                op = GPU_IR_CONST;
            }
        } else if (node->op == FLAT_MATH_GPU_IR_POS) {
            continue;
        } else if (node->op == FLAT_MATH_GPU_IR_NEG) op = GPU_IR_NEG;
        else if (node->op == FLAT_MATH_GPU_IR_ADD) op = GPU_IR_ADD;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) op = GPU_IR_SUB;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) op = GPU_IR_MUL;
        else if (node->op == FLAT_MATH_GPU_IR_DIV) op = GPU_IR_DIV;
        else if (node->op == FLAT_MATH_GPU_IR_LT) op = GPU_IR_LT;
        else if (node->op == FLAT_MATH_GPU_IR_LE) op = GPU_IR_LE;
        else if (node->op == FLAT_MATH_GPU_IR_GT) op = GPU_IR_GT;
        else if (node->op == FLAT_MATH_GPU_IR_GE) op = GPU_IR_GE;
        else if (node->op == FLAT_MATH_GPU_IR_EQ) op = GPU_IR_EQ;
        else if (node->op == FLAT_MATH_GPU_IR_NE) op = GPU_IR_NE;
        else goto cleanup_f64;
        code[instruction_count * 4u] = op;
        code[instruction_count * 4u + 1u] = arg_lo;
        code[instruction_count * 4u + 2u] = arg_hi;
        code[instruction_count * 4u + 3u] = aux;
        instruction_count++;
    }
    if (instruction_count == 0 || instruction_count > 120u) goto cleanup_f64;
    program[1] = (uint32_t)instruction_count;
    count = (uint32_t)length;

    status = flat_math_gpu_runtime_create(&runtime, &device_info,
                                          error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;
    if (!flat_math_gpu_runtime_supports_float64(runtime)) goto cleanup_f64;
    status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_ir_f64_spv,
        flat_math_gpu_ir_f64_spv_size, 5u, 0u, &pipeline, error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;

    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(input_count ? input_count : 1u) * 2u * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[0], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;
    status = flat_math_gpu_buffer_create(runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[1], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;
    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)length * result_words * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[2], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;
    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(5u + instruction_count * 4u) * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[3], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;
    status = flat_math_gpu_buffer_create(runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[4], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup_f64;

    if (flat_math_gpu_buffer_write(buffers[0], 0, input,
            (uint64_t)(input_count ? input_count : 1u) * 2u * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[3], 0, program,
            (uint64_t)(5u + instruction_count * 4u) * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[4], 0, &gpu_status_word,
            sizeof gpu_status_word, error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup_f64;
    if (flat_math_gpu_dispatch(pipeline, buffers, 5u,
            (count + 63u) / 64u, 1u, 1u, NULL, 0u,
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup_f64;
    if (flat_math_gpu_buffer_read(buffers[2], 0, result,
            (uint64_t)length * result_words * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_read(buffers[4], 0, &gpu_status_word,
            sizeof gpu_status_word, error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup_f64;
    if (gpu_status_word != 0u) {
        handled = (gpu_status_word & 2u) ? -2 : -1;
        goto cleanup_f64;
    }
    for (i = 0; i < (size_t)length; ++i) {
        if (result_kind == FLAT_SLOT_TYPE_F64) {
            double d;
            uint64_t bits = ((uint64_t)result[i * 2u + 1u] << 32) | result[i * 2u];
            memcpy(&d, &bits, sizeof d);
            if (!isfinite(d)) { handled = -1; goto cleanup_f64; }
            flat_number_set_decimal_f64(&items[i], d);
        } else if (result_kind == FLAT_SLOT_TYPE_F32) {
            float f;
            memcpy(&f, &result[i], sizeof f);
            if (!isfinite(f)) { handled = -1; goto cleanup_f64; }
            flat_number_set_decimal_f32(&items[i], f);
        } else if (result_kind == FLAT_SLOT_TYPE_S32) {
            if (flat_number_set_for_slot_kind(&items[i], result_kind, 0,
                    (int64_t)(int32_t)result[i], 0.0) != 0)
                goto cleanup_f64;
        } else
            goto cleanup_f64;
    }
    if (flat_list_build(coll, pool, items, length, &list_id) != 0) goto cleanup_f64;
    flat_value_set_list(out, list_id);
    handled = 1;

cleanup_f64:
    if (runtime) flat_math_gpu_runtime_destroy(runtime);
    free(input); free(program); free(result); free(items);
    return handled;
}

static int calc_try_gpu_rpn(
    const FlatMathGpuIr *ir, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    FlatValue *out, int root_override) {
    enum {
        GPU_IR_CONST_I = 1, GPU_IR_CONST_F = 2,
        GPU_IR_LIST_I = 3, GPU_IR_LIST_F = 4,
        GPU_IR_NEG = 5, GPU_IR_ADD = 6, GPU_IR_SUB = 7,
        GPU_IR_MUL = 8, GPU_IR_MOD = 9,
        GPU_IR_LT = 10, GPU_IR_LE = 11, GPU_IR_GT = 12,
        GPU_IR_GE = 13, GPU_IR_EQ = 14, GPU_IR_NE = 15,
        GPU_IR_FLOOR_MOD = 16, GPU_IR_DIV = 17
    };
    size_t node_count, start_index = 0, i, input_words = 0, instruction_count = 0;
    uint32_t *input = NULL, *program = NULL, *result = NULL;
    uint32_t gpu_status_word = 0;
    FlatValue *items = NULL;
    uint32_t list_id = 0;
    uint32_t *code;
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *buffers[5] = { NULL, NULL, NULL, NULL, NULL };
    FlatMathGpuDeviceInfo device_info;
    char error_text[256];
    FlatMathGpuStatus status;
    int length = -1, handled = 0, root_index;
    FlatSlotTypeKind result_kind;
    uint32_t count;

    if (!ir || !vars || !var_names || !pool || !coll || !out) return 0;
    node_count = flat_math_gpu_ir_node_count(ir);
    if (root_override >= 0) {
        if ((size_t)root_override >= node_count) return 0;
        root_index = root_override;
        node_count = (size_t)root_override + 1u;
        start_index = (size_t)calc_ir_subtree_min_index(ir, root_index);
        if ((size_t)root_index < start_index) return 0;
    } else {
        root_index = flat_math_gpu_ir_root(ir);
    }
    if (node_count == 0 || node_count > 120u) return 0;
    if (root_index < 0 || (size_t)root_index >= node_count) return 0;
    if (calc_ir_needs_rpn_f64(ir, start_index, node_count, root_index))
        return calc_try_gpu_rpn_f64(ir, vars, var_count, var_names, pool, coll, out,
                                    root_override);
    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (node && (node->type_kind == FLAT_SLOT_TYPE_S64 ||
                     node->type_kind == FLAT_SLOT_TYPE_U64))
            return calc_try_gpu_rpn64(ir, vars, var_count, var_names, pool, coll, out,
                                    root_override);
    }

    /* First pass: validate the typed post-order IR and count list words. */
    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        if (!node || !node->type_known || !calc_ir_rpn_kind_supported(node->type_kind))
            return 0;
        switch (node->op) {
        case FLAT_MATH_GPU_IR_NUMBER:
        case FLAT_MATH_GPU_IR_POS:
        case FLAT_MATH_GPU_IR_NEG:
        case FLAT_MATH_GPU_IR_ADD:
        case FLAT_MATH_GPU_IR_SUB:
        case FLAT_MATH_GPU_IR_MUL:
        case FLAT_MATH_GPU_IR_DIV:
        case FLAT_MATH_GPU_IR_MOD:
        case FLAT_MATH_GPU_IR_FLOOR_MOD:
        case FLAT_MATH_GPU_IR_LT:
        case FLAT_MATH_GPU_IR_LE:
        case FLAT_MATH_GPU_IR_GT:
        case FLAT_MATH_GPU_IR_GE:
        case FLAT_MATH_GPU_IR_EQ:
        case FLAT_MATH_GPU_IR_NE:
            break;
        case FLAT_MATH_GPU_IR_VARIABLE: {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return 0;
            if (vars[vi].tag == VAL_LIST) {
                int n;
                if (flat_list_len(coll, vars[vi].u.coll_id, &n) != 0 || n <= 0)
                    return 0;
                if (length < 0) length = n;
                else if (length != n) return 0;
                if ((size_t)n > SIZE_MAX - input_words) return -1;
                input_words += (size_t)n;
            } else if (vars[vi].tag != VAL_NUMBER && vars[vi].tag != VAL_BOOL) return 0;
            break;
        }
        default:
            return 0;
        }
        if (node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
            if (node->left < 0 || (size_t)node->left >= i) return 0;
        } else if (node->op == FLAT_MATH_GPU_IR_ADD ||
                   node->op == FLAT_MATH_GPU_IR_SUB ||
                   node->op == FLAT_MATH_GPU_IR_MUL ||
                   node->op == FLAT_MATH_GPU_IR_DIV ||
                   node->op == FLAT_MATH_GPU_IR_MOD ||
                   node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
                   calc_ir_is_comparison(node->op)) {
            const FlatMathGpuIrNode *left, *right;
            if (node->left < 0 || node->right < 0 ||
                (size_t)node->left >= i || (size_t)node->right >= i) return 0;
            left = flat_math_gpu_ir_node(ir, (size_t)node->left);
            right = flat_math_gpu_ir_node(ir, (size_t)node->right);
            if (!left || !right || !left->type_known || !right->type_known) return 0;
            if (node->op == FLAT_MATH_GPU_IR_DIV &&
                (left->type_kind != FLAT_SLOT_TYPE_F32 ||
                 right->type_kind != FLAT_SLOT_TYPE_F32 ||
                 node->type_kind != FLAT_SLOT_TYPE_F32)) return 0;
            if ((node->op == FLAT_MATH_GPU_IR_MOD ||
                 node->op == FLAT_MATH_GPU_IR_FLOOR_MOD) &&
                (left->type_kind == FLAT_SLOT_TYPE_F32 ||
                 right->type_kind == FLAT_SLOT_TYPE_F32)) return 0;
            if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
                node->op == FLAT_MATH_GPU_IR_MUL) {
                if (left->type_kind != right->type_kind &&
                    !(node->type_kind == FLAT_SLOT_TYPE_F32 &&
                      ((left->type_kind == FLAT_SLOT_TYPE_S32 && calc_ir_is_comparison(left->op)) ||
                       (right->type_kind == FLAT_SLOT_TYPE_S32 && calc_ir_is_comparison(right->op)))))
                    return 0;
            }
        }
    }
    if (length <= 0 || (uint64_t)length > UINT32_MAX ||
        input_words > UINT32_MAX || input_words > SIZE_MAX / sizeof(uint32_t))
        return 0;
    result_kind = flat_math_gpu_ir_node(ir, (size_t)root_index)->type_kind;
    if (result_kind == FLAT_SLOT_TYPE_B) return 0;

    /* Keep direct leaf integer arithmetic on the typed binary pipeline; F32
     * leaves still use the typed RPN shader below. Aggregate argument subtrees
     * pass root_override and must remain on RPN for list/scalar broadcast. */
    if (root_override < 0) {
        const FlatMathGpuIrNode *root = flat_math_gpu_ir_node(ir, (size_t)root_index);
        if (root && (root->op == FLAT_MATH_GPU_IR_ADD ||
                     root->op == FLAT_MATH_GPU_IR_SUB ||
                     root->op == FLAT_MATH_GPU_IR_MUL)) {
            const FlatMathGpuIrNode *left = flat_math_gpu_ir_node(ir, (size_t)root->left);
            const FlatMathGpuIrNode *right = flat_math_gpu_ir_node(ir, (size_t)root->right);
            if (left && right &&
                (left->op == FLAT_MATH_GPU_IR_VARIABLE || left->op == FLAT_MATH_GPU_IR_NUMBER) &&
                (right->op == FLAT_MATH_GPU_IR_VARIABLE || right->op == FLAT_MATH_GPU_IR_NUMBER) &&
                !calc_ir_kind_is_float(left->type_kind) &&
                !calc_ir_kind_is_float(right->type_kind))
                return 0;
        }
    }

    input = (uint32_t *)calloc(input_words ? input_words : 1u, sizeof(uint32_t));
    program = (uint32_t *)calloc(5u + node_count * 3u, sizeof(uint32_t));
    result = (uint32_t *)calloc((size_t)length, sizeof(uint32_t));
    items = (FlatValue *)calloc((size_t)length, sizeof(FlatValue));
    if (!input || !program || !result || !items) goto cleanup;

    program[0] = (uint32_t)length;
    program[1] = 0;
    program[2] = (uint32_t)input_words;
    program[3] = (uint32_t)result_kind;
    code = program + 5;
    input_words = 0;

    /* Second pass: emit typed RPN instructions and upload each list leaf. */
    for (i = start_index; i < node_count; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        uint32_t op = 0, arg = 0, aux = (uint32_t)node->type_kind;
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            if (calc_ir_value_to_u32(&node->number_value, node->type_kind, &arg) != 0)
                goto cleanup;
            op = node->type_kind == FLAT_SLOT_TYPE_F32 ? GPU_IR_CONST_F : GPU_IR_CONST_I;
        } else if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
            int vi = flat_native_find_var(node->text, var_count, var_names);
            const FlatValue *value;
            if (vi < 0) goto cleanup;
            value = &vars[vi];
            if (value->tag == VAL_LIST) {
                int n, j;
                if (flat_list_len(coll, value->u.coll_id, &n) != 0 || n != length ||
                    input_words > UINT32_MAX) goto cleanup;
                arg = (uint32_t)input_words;
                for (j = 0; j < length; ++j) {
                    FlatValue element;
                    if (flat_list_get(coll, value->u.coll_id, j, &element) != 0 ||
                        calc_ir_value_to_u32(&element, node->type_kind,
                            &input[input_words]) != 0) goto cleanup;
                    input_words++;
                }
                op = node->type_kind == FLAT_SLOT_TYPE_F32 ? GPU_IR_LIST_F : GPU_IR_LIST_I;
            } else {
                if (calc_ir_value_to_u32(value, node->type_kind, &arg) != 0) goto cleanup;
                op = node->type_kind == FLAT_SLOT_TYPE_F32 ? GPU_IR_CONST_F : GPU_IR_CONST_I;
            }
        } else if (node->op == FLAT_MATH_GPU_IR_POS) {
            continue;
        } else if (node->op == FLAT_MATH_GPU_IR_NEG) op = GPU_IR_NEG;
        else if (node->op == FLAT_MATH_GPU_IR_ADD) op = GPU_IR_ADD;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) op = GPU_IR_SUB;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) op = GPU_IR_MUL;
        else if (node->op == FLAT_MATH_GPU_IR_DIV) op = GPU_IR_DIV;
        else if (node->op == FLAT_MATH_GPU_IR_MOD) op = GPU_IR_MOD;
        else if (node->op == FLAT_MATH_GPU_IR_FLOOR_MOD) op = GPU_IR_FLOOR_MOD;
        else if (node->op == FLAT_MATH_GPU_IR_LT) op = GPU_IR_LT;
        else if (node->op == FLAT_MATH_GPU_IR_LE) op = GPU_IR_LE;
        else if (node->op == FLAT_MATH_GPU_IR_GT) op = GPU_IR_GT;
        else if (node->op == FLAT_MATH_GPU_IR_GE) op = GPU_IR_GE;
        else if (node->op == FLAT_MATH_GPU_IR_EQ) op = GPU_IR_EQ;
        else if (node->op == FLAT_MATH_GPU_IR_NE) op = GPU_IR_NE;
        else goto cleanup;
        code[instruction_count * 3u] = op;
        code[instruction_count * 3u + 1u] = arg;
        code[instruction_count * 3u + 2u] = aux;
        instruction_count++;
    }
    if (instruction_count == 0 || instruction_count > 120u) goto cleanup;
    program[1] = (uint32_t)instruction_count;
    count = (uint32_t)length;

    status = flat_math_gpu_runtime_create(&runtime, &device_info,
                                          error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_ir_typed32_spv,
        flat_math_gpu_ir_typed32_spv_size, 5u, 0u, &pipeline, error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;

    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(input_words ? input_words : 1u) * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[0], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[1], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime,
        ((uint64_t)length + 1u) * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[2], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime,
        (uint64_t)(5u + instruction_count * 3u) * sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[3], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;
    status = flat_math_gpu_buffer_create(runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE, &buffers[4], error_text, sizeof error_text);
    if (status != FLAT_MATH_GPU_OK) goto cleanup;

    if (flat_math_gpu_buffer_write(buffers[0], 0, input,
            (uint64_t)input_words * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[2], 0, result,
            (uint64_t)length * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[3], 0, program,
            (uint64_t)(5u + instruction_count * 3u) * sizeof(uint32_t),
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(buffers[4], 0, &gpu_status_word,
            sizeof gpu_status_word, error_text, sizeof error_text) != FLAT_MATH_GPU_OK) goto cleanup;
    if (flat_math_gpu_dispatch(pipeline, buffers, 5u,
            (count + 63u) / 64u, 1u, 1u, NULL, 0u,
            error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup;
    if (flat_math_gpu_buffer_read(buffers[2], 0, result,
            (uint64_t)length * sizeof(uint32_t), error_text, sizeof error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_read(buffers[4], 0, &gpu_status_word,
            sizeof gpu_status_word, error_text, sizeof error_text) != FLAT_MATH_GPU_OK)
        goto cleanup;
    if (gpu_status_word != 0u) { handled = (gpu_status_word & 2u) ? -2 : -1; goto cleanup; }
    for (i = 0; i < (size_t)length; ++i) {
        if (result_kind == FLAT_SLOT_TYPE_F32) {
            float value;
            memcpy(&value, &result[i], sizeof value);
            if (!isfinite(value)) { handled = -1; goto cleanup; }
            flat_number_set_decimal_f32(&items[i], value);
        } else if (result_kind == FLAT_SLOT_TYPE_U8 ||
                   result_kind == FLAT_SLOT_TYPE_U16 ||
                   result_kind == FLAT_SLOT_TYPE_U32) {
            if (flat_number_set_for_slot_kind(&items[i], result_kind, result[i], 0, 0.0) != 0)
                goto cleanup;
        } else if (result_kind == FLAT_SLOT_TYPE_S8 ||
                   result_kind == FLAT_SLOT_TYPE_S16 ||
                   result_kind == FLAT_SLOT_TYPE_S32) {
            if (flat_number_set_for_slot_kind(&items[i], result_kind, 0,
                    (int64_t)(int32_t)result[i], 0.0) != 0) goto cleanup;
        } else goto cleanup;
    }
    if (flat_list_build(coll, pool, items, length, &list_id) != 0) goto cleanup;
    flat_value_set_list(out, list_id);
    handled = 1;

cleanup:
    if (runtime) flat_math_gpu_runtime_destroy(runtime);
    free(input); free(program); free(result); free(items);
    return handled;
}


typedef struct CalcF32AggCtx {
    FlatMathGpuRuntime *runtime;
    FlatMathGpuPipeline *pipeline;
    FlatMathGpuBuffer *status_buffer;
    char error_text[256];
} CalcF32AggCtx;

static void calc_f32_agg_ctx_destroy(CalcF32AggCtx *ctx) {
    if (!ctx) return;
    if (ctx->status_buffer) flat_math_gpu_buffer_destroy(ctx->status_buffer);
    if (ctx->pipeline) flat_math_gpu_pipeline_destroy(ctx->pipeline);
    if (ctx->runtime) flat_math_gpu_runtime_destroy(ctx->runtime);
    memset(ctx, 0, sizeof *ctx);
}

static FlatMathGpuCalcErr calc_f32_agg_ctx_ensure(CalcF32AggCtx *ctx) {
    FlatMathGpuDeviceInfo device_info;
    FlatMathGpuStatus status;

    if (!ctx) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (ctx->runtime) return FLAT_MATH_GPU_CALC_OK;
    status = flat_math_gpu_runtime_create(&ctx->runtime, &device_info,
                                           ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_pipeline_create(ctx->runtime, flat_math_gpu_reduce_f32_spv,
        flat_math_gpu_reduce_f32_spv_size, 3u, (uint32_t)sizeof(uint32_t),
        &ctx->pipeline, ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_buffer_create(ctx->runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &ctx->status_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    return FLAT_MATH_GPU_CALC_OK;
}

/* count() is S64; reductions are F32/F64. Typed resolve may still widen glue to
 * F64 — coerce those scalar-glue nodes back to F32 for the calc() aggregate step. */
static void calc_ir_fixup_aggregate_scalar_glue(FlatMathGpuIr *ir) {
    size_t i, n = flat_math_gpu_ir_node_count(ir);
    for (i = 0; i < n; ++i) {
        const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, i);
        const FlatMathGpuIrNode *left, *right;
        if (!node || !node->type_known) continue;
        if (node->op != FLAT_MATH_GPU_IR_ADD && node->op != FLAT_MATH_GPU_IR_SUB &&
            node->op != FLAT_MATH_GPU_IR_MUL && node->op != FLAT_MATH_GPU_IR_DIV)
            continue;
        if (node->left < 0 || node->right < 0) continue;
        left = flat_math_gpu_ir_node(ir, (size_t)node->left);
        right = flat_math_gpu_ir_node(ir, (size_t)node->right);
        if (!left || !right || !left->type_known || !right->type_known) continue;
        {
            int left_agg = calc_ir_op_is_aggregate_call(left->op);
            int right_agg = calc_ir_op_is_aggregate_call(right->op);
            if (left_agg && right_agg) {
                FlatSlotTypeKind glue = FLAT_SLOT_TYPE_F32;
                int left_count = left->op == FLAT_MATH_GPU_IR_CALL_COUNT;
                int right_count = right->op == FLAT_MATH_GPU_IR_CALL_COUNT;
                const FlatMathGpuIrNode *peer;
                if (left_count || right_count) {
                    peer = left_count ? right : left;
                    if (peer->type_kind == FLAT_SLOT_TYPE_F64)
                        glue = FLAT_SLOT_TYPE_F64;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_F32)
                        glue = FLAT_SLOT_TYPE_F32;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_U8)
                        glue = FLAT_SLOT_TYPE_U8;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_S8)
                        glue = FLAT_SLOT_TYPE_S8;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_U16)
                        glue = FLAT_SLOT_TYPE_U16;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_S16)
                        glue = FLAT_SLOT_TYPE_S16;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_U32)
                        glue = FLAT_SLOT_TYPE_U32;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_S32)
                        glue = FLAT_SLOT_TYPE_S32;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_U64)
                        glue = FLAT_SLOT_TYPE_U64;
                    else if (peer->type_kind == FLAT_SLOT_TYPE_S64)
                        glue = FLAT_SLOT_TYPE_S64;
                } else if (left->type_kind == FLAT_SLOT_TYPE_F64 ||
                           right->type_kind == FLAT_SLOT_TYPE_F64)
                    glue = FLAT_SLOT_TYPE_F64;
                else if (left->type_kind == FLAT_SLOT_TYPE_F32 ||
                         right->type_kind == FLAT_SLOT_TYPE_F32)
                    glue = FLAT_SLOT_TYPE_F32;
                else if (left->type_kind == FLAT_SLOT_TYPE_U8 ||
                         right->type_kind == FLAT_SLOT_TYPE_U8)
                    glue = FLAT_SLOT_TYPE_U8;
                else if (left->type_kind == FLAT_SLOT_TYPE_S8 ||
                         right->type_kind == FLAT_SLOT_TYPE_S8)
                    glue = FLAT_SLOT_TYPE_S8;
                else if (left->type_kind == FLAT_SLOT_TYPE_U16 ||
                         right->type_kind == FLAT_SLOT_TYPE_U16)
                    glue = FLAT_SLOT_TYPE_U16;
                else if (left->type_kind == FLAT_SLOT_TYPE_S16 ||
                         right->type_kind == FLAT_SLOT_TYPE_S16)
                    glue = FLAT_SLOT_TYPE_S16;
                else if (left->type_kind == FLAT_SLOT_TYPE_U32 ||
                         right->type_kind == FLAT_SLOT_TYPE_U32)
                    glue = FLAT_SLOT_TYPE_U32;
                else if (left->type_kind == FLAT_SLOT_TYPE_S32 ||
                         right->type_kind == FLAT_SLOT_TYPE_S32)
                    glue = FLAT_SLOT_TYPE_S32;
                else if (left->type_kind == FLAT_SLOT_TYPE_U64 ||
                         right->type_kind == FLAT_SLOT_TYPE_U64)
                    glue = FLAT_SLOT_TYPE_U64;
                else if (left->type_kind == FLAT_SLOT_TYPE_S64 ||
                         right->type_kind == FLAT_SLOT_TYPE_S64)
                    glue = FLAT_SLOT_TYPE_S64;
                flat_math_gpu_ir_set_node_type(ir, i, glue);
                continue;
            }
        }
        if (left->type_kind == FLAT_SLOT_TYPE_S64 && calc_ir_kind_is_float(right->type_kind))
            flat_math_gpu_ir_set_node_type(ir, i, right->type_kind);
        else if (right->type_kind == FLAT_SLOT_TYPE_S64 &&
                 calc_ir_kind_is_float(left->type_kind))
            flat_math_gpu_ir_set_node_type(ir, i, left->type_kind);
        else if (left->type_kind == FLAT_SLOT_TYPE_S64 &&
                 right->type_kind == FLAT_SLOT_TYPE_S32)
            flat_math_gpu_ir_set_node_type(ir, i, FLAT_SLOT_TYPE_S32);
        else if (right->type_kind == FLAT_SLOT_TYPE_S64 &&
                 left->type_kind == FLAT_SLOT_TYPE_S32)
            flat_math_gpu_ir_set_node_type(ir, i, FLAT_SLOT_TYPE_S32);
        else if (left->type_kind == FLAT_SLOT_TYPE_S64 &&
                 right->type_kind == FLAT_SLOT_TYPE_U32)
            flat_math_gpu_ir_set_node_type(ir, i, FLAT_SLOT_TYPE_U32);
        else if (right->type_kind == FLAT_SLOT_TYPE_S64 &&
                 left->type_kind == FLAT_SLOT_TYPE_U32)
            flat_math_gpu_ir_set_node_type(ir, i, FLAT_SLOT_TYPE_U32);
    }
}

static FlatMathGpuCalcErr calc_ir_validate_calc_f32_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);

    if (!node || !node->type_known) return FLAT_MATH_GPU_CALC_TYPE;

    if (calc_ir_op_is_aggregate_call(node->op)) {
        const FlatMathGpuIrNode *argument;
        int aggregate_length = -1;
        FlatMathGpuCalcErr length_err;

        if (in_aggregate_arg) return FLAT_MATH_GPU_CALC_TYPE;
        if (node->left < 0 || node->right >= 0) return FLAT_MATH_GPU_CALC_SYNTAX;
        argument = flat_math_gpu_ir_node(ir, (size_t)node->left);
        if (calc_ir_op_is_f32_gpu_aggregate(node->op)) {
            if (!argument || !argument->type_known ||
                argument->type_kind != FLAT_SLOT_TYPE_F32)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        } else if (!argument || !argument->type_known ||
                   argument->type_kind != FLAT_SLOT_TYPE_F32)
            return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        length_err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type,
            &aggregate_length);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        if (aggregate_length == 0 &&
            !calc_ir_op_allows_empty_aggregate_list(node->op))
            return FLAT_MATH_GPU_CALC_RANGE;
        return calc_ir_validate_calc_f32_step(ir, node->left, 1, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
    }

    if (!in_aggregate_arg) {
        FlatMathGpuCalcErr err;
        if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
            node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            if (node->type_kind != FLAT_SLOT_TYPE_F32)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            err = calc_ir_validate_calc_f32_step(ir, node->left, 0, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
            return calc_ir_validate_calc_f32_step(ir, node->right, 0, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
        }
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            FlatValue coerced;
            char panic[64];
            if (flat_number_coerce_for_slot(&node->number_value, FLAT_SLOT_TYPE_F32,
                    &coerced, panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            return FLAT_MATH_GPU_CALC_OK;
        }
        if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
            node->op == FLAT_MATH_GPU_IR_PATH) {
            char root_name[64];
            const char *tail = "";
            int vi;
            FlatValue resolved;
            FlatValue coerced;
            char panic[64];
            if (node->op == FLAT_MATH_GPU_IR_PATH) {
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor;
                if (find_root(node->text, root_name, &tail) != 0)
                    return FLAT_MATH_GPU_CALC_SYNTAX;
                vi = flat_native_find_var(root_name, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
                cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, pool, coll,
                        (FlatValue *)vars, var_count, var_names, &pe) != 0)
                    return FLAT_MATH_GPU_CALC_TYPE;
            } else {
                vi = flat_native_find_var(node->text, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
            }
            if (resolved.tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
            if (resolved.tag == VAL_NUMBER &&
                flat_number_coerce_for_slot(&resolved, FLAT_SLOT_TYPE_F32, &coerced,
                    panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            if (resolved.tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
            return FLAT_MATH_GPU_CALC_OK;
        }
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }

    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH ||
        node->op == FLAT_MATH_GPU_IR_NUMBER ||
        node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_CALL_FILTER) {
        const FlatMathGpuIrNode *value;
        int domain_length = -1;
        FlatMathGpuCalcErr length_err;

        if (!in_aggregate_arg) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (node->left < 0 || node->right < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
        value = flat_math_gpu_ir_node(ir, (size_t)node->right);
        if (!value || !value->type_known || value->type_kind != FLAT_SLOT_TYPE_F32)
            return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        length_err = calc_ir_aggregate_lengths(ir, index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type, &domain_length);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        length_err = calc_ir_validate_calc_f32_step(ir, node->left, 1, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        return calc_ir_validate_calc_f32_step(ir, node->right, 1, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV ||
        node->op == FLAT_MATH_GPU_IR_MOD || node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
        calc_ir_is_comparison(node->op)) {
        FlatMathGpuCalcErr err = FLAT_MATH_GPU_CALC_OK;
        if (node->left >= 0) {
            err = calc_ir_validate_calc_f32_step(ir, node->left, 1, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        if (node->right >= 0) {
            err = calc_ir_validate_calc_f32_step(ir, node->right, 1, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

static FlatMathGpuCalcErr calc_f32_scalar_as_f32(const FlatValue *value, float *out);

static int calc_filter_mask_element_true(const FlatValue *value) {
    if (!value) return 0;
    if (value->tag == VAL_BOOL) return value->u.boolean != 0;
    if (value->tag != VAL_NUMBER) return 0;
    if (flat_number_stor(value) == FLAT_NUM_STOR_F32)
        return value->u.number.payload.f32 != 0.0f;
    return flat_number_as_f64(value) != 0.0;
}

static FlatMathGpuCalcErr calc_materialize_filter_f32_list(
    const FlatMathGpuIr *ir, int filter_index, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, FlatValue *out) {
    const FlatMathGpuIrNode *filter = flat_math_gpu_ir_node(ir, (size_t)filter_index);
    FlatValue mask_v, expr_v, coerced;
    int domain_length = -1, n_mask, n_expr, i, kept, gpu_handled;
    int *keep_row = NULL;
    FlatValue *items = NULL;
    uint32_t list_id;
    FlatMathGpuCalcErr err;
    char panic[64];

    (void)type_panic;
    (void)type_panic_sz;
    if (!filter || filter->op != FLAT_MATH_GPU_IR_CALL_FILTER ||
        filter->left < 0 || filter->right < 0 || !out)
        return FLAT_MATH_GPU_CALC_SYNTAX;
    memset(out, 0, sizeof *out);
    err = calc_ir_aggregate_lengths(ir, filter_index, vars, var_count, var_names,
        pool, coll, var_slot_types, var_has_slot_type, &domain_length);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (domain_length < 0) domain_length = 0;
    if (domain_length == 0) {
        if (flat_list_build(coll, pool, NULL, 0, &list_id) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        flat_value_set_list(out, list_id);
        return FLAT_MATH_GPU_CALC_OK;
    }
    memset(&mask_v, 0, sizeof mask_v);
    memset(&expr_v, 0, sizeof expr_v);
    gpu_handled = calc_try_gpu_rpn(ir, vars, var_count, var_names, pool, coll,
        &mask_v, filter->left);
    if (gpu_handled <= 0) {
        return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
               gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
               FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    if (mask_v.tag != VAL_LIST)
        return FLAT_MATH_GPU_CALC_TYPE;
    if (flat_list_len(coll, mask_v.u.coll_id, &n_mask) != 0 ||
        n_mask != domain_length)
        return FLAT_MATH_GPU_CALC_TYPE;
    keep_row = (int *)calloc((size_t)domain_length, sizeof(int));
    if (!keep_row) return FLAT_MATH_GPU_CALC_RANGE;
    for (i = 0; i < domain_length; ++i) {
        FlatValue mask_elt;
        if (flat_list_get(coll, mask_v.u.coll_id, i, &mask_elt) != 0) {
            free(keep_row);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        keep_row[i] = calc_filter_mask_element_true(&mask_elt);
    }
    gpu_handled = calc_try_gpu_rpn(ir, vars, var_count, var_names, pool, coll,
        &expr_v, filter->right);
    if (gpu_handled <= 0) {
        free(keep_row);
        return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
               gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
               FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    if (expr_v.tag != VAL_LIST) {
        free(keep_row);
        return FLAT_MATH_GPU_CALC_TYPE;
    }
    if (flat_list_len(coll, expr_v.u.coll_id, &n_expr) != 0 ||
        n_expr != domain_length) {
        free(keep_row);
        return FLAT_MATH_GPU_CALC_TYPE;
    }
    items = (FlatValue *)calloc((size_t)domain_length, sizeof(FlatValue));
    if (!items) {
        free(keep_row);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    kept = 0;
    for (i = 0; i < domain_length; ++i) {
        FlatValue expr_elt;
        if (!keep_row[i]) continue;
        if (flat_list_get(coll, expr_v.u.coll_id, i, &expr_elt) != 0) {
            free(keep_row);
            free(items);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        if (expr_elt.tag != VAL_NUMBER ||
            flat_number_coerce_for_slot(&expr_elt, FLAT_SLOT_TYPE_F32, &coerced,
                panic, sizeof panic) != 0) {
            free(keep_row);
            free(items);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        items[kept++] = coerced;
    }
    free(keep_row);
    if (flat_list_build(coll, pool, items, (size_t)kept, &list_id) != 0) {
        free(items);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    free(items);
    flat_value_set_list(out, list_id);
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_f32_scalar_from_ir_leaf(
    const FlatMathGpuIr *ir, int index, const FlatValue *vars, int var_count,
    const char (*var_names)[64], FlatStringPool *pool, FlatCollectionPool *coll,
    float *out_scalar) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    FlatValue resolved;

    if (!node || !out_scalar) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (node->op == FLAT_MATH_GPU_IR_NUMBER)
        return calc_f32_scalar_as_f32(&node->number_value, out_scalar);
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE) {
        int vi = flat_native_find_var(node->text, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        if (vars[vi].tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
        return calc_f32_scalar_as_f32(&vars[vi], out_scalar);
    }
    if (node->op == FLAT_MATH_GPU_IR_PATH) {
        char root_name[64];
        const char *tail = "";
        int vi;
        FlatPathErr pe = FLAT_PATH_OK;
        const char *cursor;
        if (find_root(node->text, root_name, &tail) != 0)
            return FLAT_MATH_GPU_CALC_SYNTAX;
        vi = flat_native_find_var(root_name, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        resolved = vars[vi];
        cursor = tail;
        if (flat_path_read_suffixes(&cursor, &resolved, pool, coll, (FlatValue *)vars,
                var_count, var_names, &pe) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (resolved.tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
        return calc_f32_scalar_as_f32(&resolved, out_scalar);
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

static FlatMathGpuCalcErr calc_f32_reduction_argument(
    CalcF32AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    FlatMathGpuReduceF32Op reduce_op, int nonempty_only,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, float *out_value) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    const FlatMathGpuIrNode *arg_left;
    int vi = -1, length = 0, i, gpu_handled, apply_scalar_sub = 0;
    uint32_t values_id = 0;
    FlatValue evaluated;
    uint32_t *input = NULL;
    uint32_t gpu_status = 0;
    float result = 0.0f, scalar_sub = 0.0f;
    FlatMathGpuBuffer *input_buffer = NULL;
    FlatMathGpuStatus status;
    FlatMathGpuCalcErr err;
    uint64_t input_bytes;

    if (!ctx || !ir || !out_value || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || arg->type_kind != FLAT_SLOT_TYPE_F32) return FLAT_MATH_GPU_CALC_UNSUPPORTED;

    memset(&evaluated, 0, sizeof evaluated);
    if (arg->op == FLAT_MATH_GPU_IR_CALL_FILTER) {
        err = calc_materialize_filter_f32_list(ir, arg_index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &evaluated);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        values_id = evaluated.u.coll_id;
    } else if (arg->op == FLAT_MATH_GPU_IR_SUB &&
               (arg_left = flat_math_gpu_ir_node(ir, (size_t)arg->left)) != NULL &&
               arg_left->op == FLAT_MATH_GPU_IR_CALL_FILTER) {
        err = calc_materialize_filter_f32_list(ir, arg->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &evaluated);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        err = calc_f32_scalar_from_ir_leaf(ir, arg->right, vars, var_count, var_names,
            pool, coll, &scalar_sub);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        values_id = evaluated.u.coll_id;
        apply_scalar_sub = 1;
    } else if (arg->op == FLAT_MATH_GPU_IR_VARIABLE) {
        vi = flat_native_find_var(arg->text, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        if (vars[vi].tag != VAL_LIST || !var_has_slot_type || !var_slot_types ||
            !var_has_slot_type[vi] || !var_slot_types[vi].list_slot ||
            var_slot_types[vi].list_rank != 1 ||
            var_slot_types[vi].kind != FLAT_SLOT_TYPE_F32) {
            if (type_panic && type_panic_sz)
                snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
            return FLAT_MATH_GPU_CALC_TYPE_STRICT;
        }
        values_id = vars[vi].u.coll_id;
    } else {
        gpu_handled = calc_try_gpu_rpn(ir, vars, var_count, var_names, pool, coll,
                                       &evaluated, arg_index);
        if (gpu_handled <= 0 || evaluated.tag != VAL_LIST) {
            return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
                   gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
                   FLAT_MATH_GPU_CALC_UNSUPPORTED;
        }
        values_id = evaluated.u.coll_id;
    }
    if (flat_list_len(coll, values_id, &length) != 0 || length < 0 ||
        (uint64_t)length > UINT32_MAX ||
        (size_t)length > (SIZE_MAX / sizeof(uint32_t)) - 1u)
        return FLAT_MATH_GPU_CALC_RANGE;
    if (length == 0 && (nonempty_only || reduce_op != FLAT_MATH_GPU_REDUCE_F32_SUM))
        return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_f32_agg_ctx_ensure(ctx);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    input_bytes = ((uint64_t)length + 1u) * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(ctx->runtime, input_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &input_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    input = (uint32_t *)calloc((size_t)length + 1u, sizeof(uint32_t));
    if (!input) {
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    input[0] = (uint32_t)length;
    for (i = 0; i < length; ++i) {
        FlatValue value;
        float element;
        if (flat_list_get(coll, values_id, i, &value) != 0 ||
            calc_f32_scalar_as_f32(&value, &element) != FLAT_MATH_GPU_CALC_OK) {
            free(input);
            flat_math_gpu_buffer_destroy(input_buffer);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        if (apply_scalar_sub) {
            element -= scalar_sub;
            if (!isfinite(element)) {
                free(input);
                flat_math_gpu_buffer_destroy(input_buffer);
                return FLAT_MATH_GPU_CALC_RANGE;
            }
        }
        memcpy(&input[(size_t)i + 1u], &element, sizeof(uint32_t));
    }
    gpu_status = 0u;
    if (flat_math_gpu_buffer_write(input_buffer, 0u, input, input_bytes,
        ctx->error_text, sizeof ctx->error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(ctx->status_buffer, 0u, &gpu_status,
            sizeof gpu_status, ctx->error_text, sizeof ctx->error_text) !=
            FLAT_MATH_GPU_OK) {
        free(input);
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    free(input);
    status = flat_math_gpu_reduce_f32_dispatch(ctx->pipeline, input_buffer,
        ctx->status_buffer, (uint32_t)length, reduce_op, &result, &gpu_status,
        ctx->error_text, sizeof ctx->error_text);
    flat_math_gpu_buffer_destroy(input_buffer);
    if (status == FLAT_MATH_GPU_ERROR_RANGE) return FLAT_MATH_GPU_CALC_RANGE;
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (gpu_status != 0u || !isfinite(result)) return FLAT_MATH_GPU_CALC_RANGE;
    *out_value = result;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_f32_avg_argument(
    CalcF32AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, float *out_avg) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int length = -1;
    float sum, mean;
    FlatMathGpuCalcErr err;

    if (!out_avg || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || !arg->type_known || arg->type_kind != FLAT_SLOT_TYPE_F32)
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    err = calc_ir_aggregate_lengths(ir, arg_index, vars, var_count, var_names,
        pool, coll, var_slot_types, var_has_slot_type, &length);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (length <= 0) return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_f32_reduction_argument(ctx, ir, arg_index, FLAT_MATH_GPU_REDUCE_F32_SUM,
        1, vars, var_count, var_names, pool, coll, var_slot_types, var_has_slot_type,
        type_panic, type_panic_sz, &sum);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    mean = sum / (float)length;
    if (!isfinite(mean)) return FLAT_MATH_GPU_CALC_RANGE;
    *out_avg = mean;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_f32_scalar_as_f32(const FlatValue *value, float *out) {
    FlatValue coerced;
    char panic[64];
    const FlatValue *use = value;
    if (!value || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (value->tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
    if (flat_number_stor(value) != FLAT_NUM_STOR_F32) {
        if (flat_number_coerce_for_slot(value, FLAT_SLOT_TYPE_F32, &coerced,
                panic, sizeof panic) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        use = &coerced;
    }
    *out = use->u.number.payload.f32;
    return isfinite(*out) ? FLAT_MATH_GPU_CALC_OK : FLAT_MATH_GPU_CALC_RANGE;
}

static FlatMathGpuCalcErr calc_eval_calc_f32_node(
    CalcF32AggCtx *ctx, const FlatMathGpuIr *ir, int index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, FlatValue *out) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    FlatMathGpuCalcErr err;

    if (!node || !out) return FLAT_MATH_GPU_CALC_SYNTAX;

    if (calc_ir_op_is_f32_reduction(node->op)) {
        float reduced;
        err = calc_f32_reduction_argument(ctx, ir, node->left,
            calc_ir_reduction_op(node->op), 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &reduced);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f32(out, reduced);
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (calc_ir_op_is_avg(node->op)) {
        float avg;
        err = calc_f32_avg_argument(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &avg);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f32(out, avg);
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_CALL_COUNT) {
        int aggregate_length = -1;
        const FlatMathGpuIrNode *count_arg =
            flat_math_gpu_ir_node(ir, (size_t)node->left);
        if (!count_arg) return FLAT_MATH_GPU_CALC_SYNTAX;
        if (count_arg->op == FLAT_MATH_GPU_IR_CALL_FILTER) {
            FlatValue filtered;
            memset(&filtered, 0, sizeof filtered);
            err = calc_materialize_filter_f32_list(ir, node->left, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type,
                type_panic, type_panic_sz, &filtered);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
            if (filtered.tag != VAL_LIST ||
                flat_list_len(coll, filtered.u.coll_id, &aggregate_length) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                    var_names, pool, coll))
                return FLAT_MATH_GPU_CALC_TYPE;
            err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type, &aggregate_length);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        if (aggregate_length < 0) aggregate_length = 0;
        memset(out, 0, sizeof *out);
        if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64, 0,
                (int64_t)aggregate_length, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
        memset(out, 0, sizeof *out);
        *out = node->number_value;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
        node->op == FLAT_MATH_GPU_IR_PATH) {
        char root_name[64];
        const char *tail = "";
        int vi;
        FlatPathErr pe = FLAT_PATH_OK;
        const char *cursor;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (find_root(node->text, root_name, &tail) != 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root_name, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, out, pool, coll, (FlatValue *)vars,
                    var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
        FlatValue left_value, right_value;
        float left, right, result;
        err = calc_eval_calc_f32_node(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &left_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        err = calc_eval_calc_f32_node(ctx, ir, node->right, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &right_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (calc_f32_scalar_as_f32(&left_value, &left) != FLAT_MATH_GPU_CALC_OK ||
            calc_f32_scalar_as_f32(&right_value, &right) != FLAT_MATH_GPU_CALC_OK)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (node->op == FLAT_MATH_GPU_IR_ADD) result = left + right;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) result = left - right;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) result = left * right;
        else {
            if (right == 0.0f) return FLAT_MATH_GPU_CALC_DIVZERO;
            result = left / right;
        }
        if (!isfinite(result)) return FLAT_MATH_GPU_CALC_RANGE;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f32(out, result);
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

typedef struct CalcF64AggCtx {
    FlatMathGpuRuntime *runtime;
    FlatMathGpuPipeline *pipeline;
    FlatMathGpuBuffer *status_buffer;
    char error_text[256];
} CalcF64AggCtx;

static void calc_f64_agg_ctx_destroy(CalcF64AggCtx *ctx) {
    if (!ctx) return;
    if (ctx->status_buffer) flat_math_gpu_buffer_destroy(ctx->status_buffer);
    if (ctx->pipeline) flat_math_gpu_pipeline_destroy(ctx->pipeline);
    if (ctx->runtime) flat_math_gpu_runtime_destroy(ctx->runtime);
    memset(ctx, 0, sizeof *ctx);
}

static FlatMathGpuCalcErr calc_f64_agg_ctx_ensure(CalcF64AggCtx *ctx) {
    FlatMathGpuDeviceInfo device_info;
    FlatMathGpuStatus status;

    if (!ctx) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (ctx->runtime) return FLAT_MATH_GPU_CALC_OK;
    status = flat_math_gpu_runtime_create(&ctx->runtime, &device_info,
                                           ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (!flat_math_gpu_runtime_supports_float64(ctx->runtime))
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_pipeline_create(ctx->runtime, flat_math_gpu_reduce_f64_spv,
        flat_math_gpu_reduce_f64_spv_size, 3u, (uint32_t)sizeof(uint32_t),
        &ctx->pipeline, ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_buffer_create(ctx->runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &ctx->status_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    return FLAT_MATH_GPU_CALC_OK;
}


static FlatMathGpuCalcErr calc_ir_validate_calc_f64_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);

    if (!node || !node->type_known) return FLAT_MATH_GPU_CALC_TYPE;

    if (calc_ir_op_is_aggregate_call(node->op)) {
        const FlatMathGpuIrNode *argument;
        int aggregate_length = -1;
        FlatMathGpuCalcErr length_err;

        if (in_aggregate_arg) return FLAT_MATH_GPU_CALC_TYPE;
        if (node->left < 0 || node->right >= 0) return FLAT_MATH_GPU_CALC_SYNTAX;
        argument = flat_math_gpu_ir_node(ir, (size_t)node->left);
        if (calc_ir_op_is_f32_gpu_aggregate(node->op)) {
            if (!argument || !argument->type_known ||
                argument->type_kind != FLAT_SLOT_TYPE_F64)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        } else if (!argument || !argument->type_known ||
                   argument->type_kind != FLAT_SLOT_TYPE_F64)
            return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        length_err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type,
            &aggregate_length);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        if (aggregate_length == 0 &&
            !calc_ir_op_allows_empty_aggregate_list(node->op))
            return FLAT_MATH_GPU_CALC_RANGE;
        return calc_ir_validate_calc_f64_step(ir, node->left, 1, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
    }

    if (!in_aggregate_arg) {
        FlatMathGpuCalcErr err;
        if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
            node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            if (node->type_kind != FLAT_SLOT_TYPE_F64)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            err = calc_ir_validate_calc_f64_step(ir, node->left, 0, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
            return calc_ir_validate_calc_f64_step(ir, node->right, 0, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
        }
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            FlatValue coerced;
            char panic[64];
            if (flat_number_coerce_for_slot(&node->number_value, FLAT_SLOT_TYPE_F64,
                    &coerced, panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            return FLAT_MATH_GPU_CALC_OK;
        }
        if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
            node->op == FLAT_MATH_GPU_IR_PATH) {
            char root_name[64];
            const char *tail = "";
            int vi;
            FlatValue resolved;
            FlatValue coerced;
            char panic[64];
            if (node->op == FLAT_MATH_GPU_IR_PATH) {
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor;
                if (find_root(node->text, root_name, &tail) != 0)
                    return FLAT_MATH_GPU_CALC_SYNTAX;
                vi = flat_native_find_var(root_name, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
                cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, pool, coll,
                        (FlatValue *)vars, var_count, var_names, &pe) != 0)
                    return FLAT_MATH_GPU_CALC_TYPE;
            } else {
                vi = flat_native_find_var(node->text, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
            }
            if (resolved.tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
            if (resolved.tag == VAL_NUMBER &&
                flat_number_coerce_for_slot(&resolved, FLAT_SLOT_TYPE_F64, &coerced,
                    panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            if (resolved.tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
            return FLAT_MATH_GPU_CALC_OK;
        }
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }

    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH ||
        node->op == FLAT_MATH_GPU_IR_NUMBER ||
        node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV ||
        node->op == FLAT_MATH_GPU_IR_MOD || node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
        calc_ir_is_comparison(node->op)) {
        FlatMathGpuCalcErr err = FLAT_MATH_GPU_CALC_OK;
        if (node->left >= 0) {
            err = calc_ir_validate_calc_f64_step(ir, node->left, 1, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        if (node->right >= 0) {
            err = calc_ir_validate_calc_f64_step(ir, node->right, 1, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}


static FlatMathGpuCalcErr calc_f64_reduction_argument(
    CalcF64AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    FlatMathGpuReduceF64Op reduce_op, int nonempty_only,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, double *out_value) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int vi = -1, length = 0, i, gpu_handled;
    uint32_t values_id = 0;
    FlatValue evaluated;
    uint32_t *input = NULL;
    uint32_t gpu_status = 0;
    double result = 0.0;
    FlatMathGpuBuffer *input_buffer = NULL;
    FlatMathGpuStatus status;
    FlatMathGpuCalcErr err;
    uint64_t input_bytes;

    if (!ctx || !ir || !out_value || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || arg->type_kind != FLAT_SLOT_TYPE_F64) return FLAT_MATH_GPU_CALC_UNSUPPORTED;

    if (arg->op == FLAT_MATH_GPU_IR_VARIABLE) {
        vi = flat_native_find_var(arg->text, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        if (vars[vi].tag != VAL_LIST || !var_has_slot_type || !var_slot_types ||
            !var_has_slot_type[vi] || !var_slot_types[vi].list_slot ||
            var_slot_types[vi].list_rank != 1 ||
            var_slot_types[vi].kind != FLAT_SLOT_TYPE_F64) {
            if (type_panic && type_panic_sz)
                snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
            return FLAT_MATH_GPU_CALC_TYPE_STRICT;
        }
        values_id = vars[vi].u.coll_id;
    } else {
        memset(&evaluated, 0, sizeof evaluated);
        gpu_handled = calc_try_gpu_rpn_f64(ir, vars, var_count, var_names, pool, coll,
                                       &evaluated, arg_index);
        if (gpu_handled <= 0 || evaluated.tag != VAL_LIST) {
            return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
                   gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
                   FLAT_MATH_GPU_CALC_UNSUPPORTED;
        }
        values_id = evaluated.u.coll_id;
    }
    if (flat_list_len(coll, values_id, &length) != 0 || length < 0 ||
        (uint64_t)length > UINT32_MAX ||
        (size_t)length > (SIZE_MAX / sizeof(uint32_t)) - 1u)
        return FLAT_MATH_GPU_CALC_RANGE;
    if (length == 0 && (nonempty_only || reduce_op != FLAT_MATH_GPU_REDUCE_F64_SUM))
        return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_f64_agg_ctx_ensure(ctx);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    input_bytes = ((uint64_t)length * 2u + 1u) * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(ctx->runtime, input_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &input_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    input = (uint32_t *)calloc((size_t)length * 2u + 1u, sizeof(uint32_t));
    if (!input) {
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    input[0] = (uint32_t)length;
    for (i = 0; i < length; ++i) {
        FlatValue value;
        if (flat_list_get(coll, values_id, i, &value) != 0 ||
            value.tag != VAL_NUMBER || flat_number_stor(&value) != FLAT_NUM_STOR_F64) {
            free(input);
            flat_math_gpu_buffer_destroy(input_buffer);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        memcpy(&input[(size_t)i * 2u + 1u], &value.u.number.payload.f64, sizeof(double));
    }
    gpu_status = 0u;
    if (flat_math_gpu_buffer_write(input_buffer, 0u, input, input_bytes,
            ctx->error_text, sizeof ctx->error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(ctx->status_buffer, 0u, &gpu_status,
            sizeof gpu_status, ctx->error_text, sizeof ctx->error_text) !=
            FLAT_MATH_GPU_OK) {
        free(input);
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    free(input);
    status = flat_math_gpu_reduce_f64_dispatch(ctx->pipeline, input_buffer,
        ctx->status_buffer, (uint32_t)length, reduce_op, &result, &gpu_status,
        ctx->error_text, sizeof ctx->error_text);
    flat_math_gpu_buffer_destroy(input_buffer);
    if (status == FLAT_MATH_GPU_ERROR_RANGE) return FLAT_MATH_GPU_CALC_RANGE;
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (gpu_status != 0u || !isfinite(result)) return FLAT_MATH_GPU_CALC_RANGE;
    *out_value = result;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_f64_avg_argument(
    CalcF64AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, double *out_avg) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int length = -1;
    double sum, mean;
    FlatMathGpuCalcErr err;

    if (!out_avg || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || !arg->type_known || arg->type_kind != FLAT_SLOT_TYPE_F64)
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    err = calc_ir_aggregate_lengths(ir, arg_index, vars, var_count, var_names,
        pool, coll, var_slot_types, var_has_slot_type, &length);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (length <= 0) return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_f64_reduction_argument(ctx, ir, arg_index, FLAT_MATH_GPU_REDUCE_F64_SUM,
        1, vars, var_count, var_names, pool, coll, var_slot_types, var_has_slot_type,
        type_panic, type_panic_sz, &sum);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    mean = sum / (double)length;
    if (!isfinite(mean)) return FLAT_MATH_GPU_CALC_RANGE;
    *out_avg = mean;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_f64_scalar_as_f64(const FlatValue *value, double *out) {
    FlatValue coerced;
    char panic[64];
    const FlatValue *use = value;
    if (!value || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (value->tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
    if (flat_number_stor(value) != FLAT_NUM_STOR_F64) {
        if (flat_number_coerce_for_slot(value, FLAT_SLOT_TYPE_F64, &coerced,
                panic, sizeof panic) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        use = &coerced;
    }
    *out = use->u.number.payload.f64;
    return isfinite(*out) ? FLAT_MATH_GPU_CALC_OK : FLAT_MATH_GPU_CALC_RANGE;
}

static FlatMathGpuCalcErr calc_eval_calc_f64_node(
    CalcF64AggCtx *ctx, const FlatMathGpuIr *ir, int index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, FlatValue *out) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    FlatMathGpuCalcErr err;

    if (!node || !out) return FLAT_MATH_GPU_CALC_SYNTAX;

    if (calc_ir_op_is_f32_reduction(node->op)) {
        double reduced;
        err = calc_f64_reduction_argument(ctx, ir, node->left,
            calc_ir_reduction_op_f64(node->op), 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &reduced);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f64(out, reduced);
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (calc_ir_op_is_avg(node->op)) {
        double avg;
        err = calc_f64_avg_argument(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &avg);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f64(out, avg);
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_CALL_COUNT) {
        int aggregate_length = -1;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type, &aggregate_length);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (aggregate_length < 0) aggregate_length = 0;
        memset(out, 0, sizeof *out);
        if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64, 0,
                (int64_t)aggregate_length, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
        memset(out, 0, sizeof *out);
        *out = node->number_value;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
        node->op == FLAT_MATH_GPU_IR_PATH) {
        char root_name[64];
        const char *tail = "";
        int vi;
        FlatPathErr pe = FLAT_PATH_OK;
        const char *cursor;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (find_root(node->text, root_name, &tail) != 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root_name, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, out, pool, coll, (FlatValue *)vars,
                    var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
        FlatValue left_value, right_value;
        double left, right, result;
        err = calc_eval_calc_f64_node(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &left_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        err = calc_eval_calc_f64_node(ctx, ir, node->right, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &right_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (calc_f64_scalar_as_f64(&left_value, &left) != FLAT_MATH_GPU_CALC_OK ||
            calc_f64_scalar_as_f64(&right_value, &right) != FLAT_MATH_GPU_CALC_OK)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (node->op == FLAT_MATH_GPU_IR_ADD) result = left + right;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) result = left - right;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) result = left * right;
        else {
            if (right == 0.0) return FLAT_MATH_GPU_CALC_DIVZERO;
            result = left / right;
        }
        if (!isfinite(result)) return FLAT_MATH_GPU_CALC_RANGE;
        memset(out, 0, sizeof *out);
        flat_number_set_decimal_f64(out, result);
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}



typedef struct CalcI32AggCtx {
    FlatMathGpuRuntime *runtime;
    FlatMathGpuPipeline *pipeline;
    FlatMathGpuBuffer *status_buffer;
    FlatSlotTypeKind int_kind;
    char error_text[256];
} CalcI32AggCtx;

static void calc_i32_agg_ctx_destroy(CalcI32AggCtx *ctx) {
    if (!ctx) return;
    if (ctx->status_buffer) flat_math_gpu_buffer_destroy(ctx->status_buffer);
    if (ctx->pipeline) flat_math_gpu_pipeline_destroy(ctx->pipeline);
    if (ctx->runtime) flat_math_gpu_runtime_destroy(ctx->runtime);
    memset(ctx, 0, sizeof *ctx);
}

static FlatMathGpuCalcErr calc_i32_agg_ctx_ensure(CalcI32AggCtx *ctx) {
    FlatMathGpuDeviceInfo device_info;
    FlatMathGpuStatus status;
    if (!ctx) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (ctx->runtime) return FLAT_MATH_GPU_CALC_OK;
    status = flat_math_gpu_runtime_create(&ctx->runtime, &device_info,
                                           ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_pipeline_create(ctx->runtime, flat_math_gpu_reduce_i32_spv,
        flat_math_gpu_reduce_i32_spv_size, 3u, (uint32_t)sizeof(FlatMathGpuReduceI32Params),
        &ctx->pipeline, ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_buffer_create(ctx->runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &ctx->status_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    return FLAT_MATH_GPU_CALC_OK;
}
static FlatMathGpuCalcErr calc_ir_validate_calc_width32_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        FlatSlotTypeKind int_kind,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);

    if (!node || !node->type_known) return FLAT_MATH_GPU_CALC_TYPE;

    if (calc_ir_op_is_aggregate_call(node->op)) {
        const FlatMathGpuIrNode *argument;
        int aggregate_length = -1;
        FlatMathGpuCalcErr length_err;

        if (in_aggregate_arg) return FLAT_MATH_GPU_CALC_TYPE;
        if (node->left < 0 || node->right >= 0) return FLAT_MATH_GPU_CALC_SYNTAX;
        argument = flat_math_gpu_ir_node(ir, (size_t)node->left);
        if (calc_ir_op_is_f32_gpu_aggregate(node->op)) {
            if (!argument || !argument->type_known ||
                argument->type_kind != int_kind)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        } else if (!argument || !argument->type_known ||
                   argument->type_kind != int_kind)
            return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        length_err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type,
            &aggregate_length);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        if (aggregate_length == 0 &&
            !calc_ir_op_allows_empty_aggregate_list(node->op))
            return FLAT_MATH_GPU_CALC_RANGE;
        return calc_ir_validate_calc_width32_step(ir, node->left, 1, int_kind, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
    }

    if (!in_aggregate_arg) {
        FlatMathGpuCalcErr err;
        if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
            node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            if (node->type_kind != int_kind)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            err = calc_ir_validate_calc_width32_step(ir, node->left, 0, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
            return calc_ir_validate_calc_width32_step(ir, node->right, 0, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
        }
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            FlatValue coerced;
            char panic[64];
            if (flat_number_coerce_for_slot(&node->number_value, int_kind,
                    &coerced, panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            return FLAT_MATH_GPU_CALC_OK;
        }
        if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
            node->op == FLAT_MATH_GPU_IR_PATH) {
            char root_name[64];
            const char *tail = "";
            int vi;
            FlatValue resolved;
            FlatValue coerced;
            char panic[64];
            if (node->op == FLAT_MATH_GPU_IR_PATH) {
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor;
                if (find_root(node->text, root_name, &tail) != 0)
                    return FLAT_MATH_GPU_CALC_SYNTAX;
                vi = flat_native_find_var(root_name, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
                cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, pool, coll,
                        (FlatValue *)vars, var_count, var_names, &pe) != 0)
                    return FLAT_MATH_GPU_CALC_TYPE;
            } else {
                vi = flat_native_find_var(node->text, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
            }
            if (resolved.tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
            if (resolved.tag == VAL_NUMBER &&
                flat_number_coerce_for_slot(&resolved, int_kind, &coerced,
                    panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            if (resolved.tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
            return FLAT_MATH_GPU_CALC_OK;
        }
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }

    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH ||
        node->op == FLAT_MATH_GPU_IR_NUMBER ||
        node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV ||
        node->op == FLAT_MATH_GPU_IR_MOD || node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
        calc_ir_is_comparison(node->op)) {
        FlatMathGpuCalcErr err = FLAT_MATH_GPU_CALC_OK;
        if (node->left >= 0) {
            err = calc_ir_validate_calc_width32_step(ir, node->left, 1, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        if (node->right >= 0) {
            err = calc_ir_validate_calc_width32_step(ir, node->right, 1, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}


static FlatMathGpuCalcErr calc_ir_validate_calc_i32_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_S32, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_u32_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_U32, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_s8_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_S8, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_u8_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_U8, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_s16_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_S16, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_u16_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width32_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_U16, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_i32_reduction_argument(
    CalcI32AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    FlatMathGpuReduceI32Op reduce_op, int nonempty_only,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, int32_t *out_value) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int vi = -1, length = 0, i, gpu_handled;
    uint32_t values_id = 0;
    FlatValue evaluated;
    uint32_t *input = NULL;
    uint32_t gpu_status = 0;
    int32_t result = 0;
    FlatMathGpuBuffer *input_buffer = NULL;
    FlatMathGpuStatus status;
    FlatMathGpuCalcErr err;
    uint64_t input_bytes;

    if (!ctx || !ir || !out_value || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || arg->type_kind != ctx->int_kind) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (arg->op == FLAT_MATH_GPU_IR_VARIABLE) {
        vi = flat_native_find_var(arg->text, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        if (vars[vi].tag != VAL_LIST || !var_has_slot_type || !var_slot_types ||
            !var_has_slot_type[vi] || !var_slot_types[vi].list_slot ||
            var_slot_types[vi].list_rank != 1 ||
            var_slot_types[vi].kind != ctx->int_kind) {
            if (type_panic && type_panic_sz)
                snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
            return FLAT_MATH_GPU_CALC_TYPE_STRICT;
        }
        values_id = vars[vi].u.coll_id;
    } else {
        memset(&evaluated, 0, sizeof evaluated);
        gpu_handled = calc_try_gpu_rpn(ir, vars, var_count, var_names, pool, coll,
                                       &evaluated, arg_index);
        if (gpu_handled <= 0 || evaluated.tag != VAL_LIST) {
            return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
                   gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
                   FLAT_MATH_GPU_CALC_UNSUPPORTED;
        }
        values_id = evaluated.u.coll_id;
    }
    if (flat_list_len(coll, values_id, &length) != 0 || length < 0 ||
        (uint64_t)length > UINT32_MAX ||
        (size_t)length > (SIZE_MAX / sizeof(uint32_t)) - 1u)
        return FLAT_MATH_GPU_CALC_RANGE;
    if (length == 0 && (nonempty_only || reduce_op != FLAT_MATH_GPU_REDUCE_I32_SUM))
        return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_i32_agg_ctx_ensure(ctx);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    input_bytes = ((uint64_t)length + 1u) * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(ctx->runtime, input_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &input_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    input = (uint32_t *)calloc((size_t)length + 1u, sizeof(uint32_t));
    if (!input) {
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    input[0] = (uint32_t)length;
    for (i = 0; i < length; ++i) {
        FlatValue value;
        uint32_t word_u;
        if (flat_list_get(coll, values_id, i, &value) != 0 ||
            value.tag != VAL_NUMBER ||
            calc_ir_value_to_u32(&value, ctx->int_kind, &word_u) != 0) {
            free(input);
            flat_math_gpu_buffer_destroy(input_buffer);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        input[(size_t)i + 1u] = word_u;
    }
    gpu_status = 0u;
    if (flat_math_gpu_buffer_write(input_buffer, 0u, input, input_bytes,
            ctx->error_text, sizeof ctx->error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(ctx->status_buffer, 0u, &gpu_status,
            sizeof gpu_status, ctx->error_text, sizeof ctx->error_text) !=
            FLAT_MATH_GPU_OK) {
        free(input);
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    free(input);
    status = flat_math_gpu_reduce_i32_dispatch(ctx->pipeline, input_buffer,
        ctx->status_buffer, (uint32_t)length, reduce_op,
        calc_ir_width32_reduce_is_unsigned(ctx->int_kind), &result, &gpu_status,
        ctx->error_text, sizeof ctx->error_text);
    flat_math_gpu_buffer_destroy(input_buffer);
    if (status == FLAT_MATH_GPU_ERROR_RANGE) return FLAT_MATH_GPU_CALC_RANGE;
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (gpu_status != 0u) return FLAT_MATH_GPU_CALC_RANGE;
    *out_value = result;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_i32_avg_argument(
    CalcI32AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, int32_t *out_avg) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int length = -1;
    int32_t sum;
    int64_t mean;
    FlatMathGpuCalcErr err;

    if (!out_avg || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || !arg->type_known || arg->type_kind != ctx->int_kind)
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    err = calc_ir_aggregate_lengths(ir, arg_index, vars, var_count, var_names,
        pool, coll, var_slot_types, var_has_slot_type, &length);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (length <= 0) return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_i32_reduction_argument(ctx, ir, arg_index, FLAT_MATH_GPU_REDUCE_I32_SUM,
        1, vars, var_count, var_names, pool, coll, var_slot_types, var_has_slot_type,
        type_panic, type_panic_sz, &sum);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (calc_ir_width32_reduce_is_unsigned(ctx->int_kind)) {
        *out_avg = (int32_t)(uint32_t)((uint64_t)(uint32_t)sum / (uint64_t)length);
        return FLAT_MATH_GPU_CALC_OK;
    }
    mean = (int64_t)sum / (int64_t)length;
    if (mean < -2147483648LL || mean > 2147483647LL) return FLAT_MATH_GPU_CALC_RANGE;
    *out_avg = (int32_t)mean;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_width32_set_out_i32(
        FlatValue *out, FlatSlotTypeKind int_kind, int32_t raw) {
    memset(out, 0, sizeof *out);
    if (calc_ir_width32_reduce_is_unsigned(int_kind)) {
        if (flat_number_set_for_slot_kind(out, int_kind,
                (uint64_t)(uint32_t)raw, 0, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (flat_number_set_for_slot_kind(out, int_kind, 0, (int64_t)raw, 0.0) != 0)
        return FLAT_MATH_GPU_CALC_RANGE;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_width32_scalar_as_i32(
        FlatSlotTypeKind int_kind, const FlatValue *value, int32_t *out) {
    uint32_t raw;
    if (!value || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (value->tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
    if (calc_ir_value_to_u32(value, int_kind, &raw) != 0)
        return FLAT_MATH_GPU_CALC_TYPE;
    *out = (int32_t)raw;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_eval_calc_i32_node(
    CalcI32AggCtx *ctx, const FlatMathGpuIr *ir, int index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, FlatValue *out) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    FlatMathGpuCalcErr err;

    if (!node || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (calc_ir_op_is_f32_reduction(node->op)) {
        int32_t reduced;
        err = calc_i32_reduction_argument(ctx, ir, node->left,
            calc_ir_reduction_op_i32(node->op), 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &reduced);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        return calc_width32_set_out_i32(out, ctx->int_kind, reduced);
    }
    if (calc_ir_op_is_avg(node->op)) {
        int32_t avg;
        err = calc_i32_avg_argument(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &avg);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        return calc_width32_set_out_i32(out, ctx->int_kind, avg);
    }
    if (node->op == FLAT_MATH_GPU_IR_CALL_COUNT) {
        int aggregate_length = -1;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type, &aggregate_length);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (aggregate_length < 0) aggregate_length = 0;
        memset(out, 0, sizeof *out);
        if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64, 0,
                (int64_t)aggregate_length, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
        memset(out, 0, sizeof *out);
        *out = node->number_value;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH) {
        char root_name[64];
        const char *tail = "";
        int vi;
        FlatPathErr pe = FLAT_PATH_OK;
        const char *cursor;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (find_root(node->text, root_name, &tail) != 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root_name, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, out, pool, coll, (FlatValue *)vars,
                    var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
        FlatValue left_value, right_value;
        int32_t left, right;
        int64_t wide_s;
        uint64_t wide_u;
        err = calc_eval_calc_i32_node(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &left_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        err = calc_eval_calc_i32_node(ctx, ir, node->right, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &right_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (calc_width32_scalar_as_i32(ctx->int_kind, &left_value, &left) !=
                FLAT_MATH_GPU_CALC_OK ||
            calc_width32_scalar_as_i32(ctx->int_kind, &right_value, &right) !=
                FLAT_MATH_GPU_CALC_OK)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (calc_ir_width32_reduce_is_unsigned(ctx->int_kind)) {
            uint32_t ul = (uint32_t)left, ur = (uint32_t)right, res_u;
            uint64_t umax = calc_ir_width32_unsigned_max(ctx->int_kind);
            wide_u = ul;
            if (node->op == FLAT_MATH_GPU_IR_ADD) {
                wide_u += (uint64_t)ur;
                if (wide_u > umax) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = (uint32_t)wide_u;
            } else if (node->op == FLAT_MATH_GPU_IR_SUB) {
                if (ur > ul) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = ul - ur;
            } else if (node->op == FLAT_MATH_GPU_IR_MUL) {
                wide_u *= (uint64_t)ur;
                if (wide_u > umax) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = (uint32_t)wide_u;
            } else {
                if (ur == 0u) return FLAT_MATH_GPU_CALC_DIVZERO;
                res_u = ul / ur;
            }
            return calc_width32_set_out_i32(out, ctx->int_kind, (int32_t)res_u);
        }
        wide_s = (int64_t)left;
        if (node->op == FLAT_MATH_GPU_IR_ADD) wide_s += (int64_t)right;
        else if (node->op == FLAT_MATH_GPU_IR_SUB) wide_s -= (int64_t)right;
        else if (node->op == FLAT_MATH_GPU_IR_MUL) wide_s *= (int64_t)right;
        else {
            if (right == 0) return FLAT_MATH_GPU_CALC_DIVZERO;
            wide_s /= (int64_t)right;
        }
        if (wide_s < -2147483648LL || wide_s > 2147483647LL) return FLAT_MATH_GPU_CALC_RANGE;
        return calc_width32_set_out_i32(out, ctx->int_kind, (int32_t)wide_s);
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

typedef struct CalcI64AggCtx {
    FlatMathGpuRuntime *runtime;
    FlatMathGpuPipeline *pipeline;
    FlatMathGpuBuffer *status_buffer;
    FlatSlotTypeKind int_kind;
    char error_text[256];
} CalcI64AggCtx;

static void calc_i64_agg_ctx_destroy(CalcI64AggCtx *ctx) {
    if (!ctx) return;
    if (ctx->status_buffer) flat_math_gpu_buffer_destroy(ctx->status_buffer);
    if (ctx->pipeline) flat_math_gpu_pipeline_destroy(ctx->pipeline);
    if (ctx->runtime) flat_math_gpu_runtime_destroy(ctx->runtime);
    memset(ctx, 0, sizeof *ctx);
}

static FlatMathGpuCalcErr calc_i64_agg_ctx_ensure(CalcI64AggCtx *ctx) {
    FlatMathGpuDeviceInfo device_info;
    FlatMathGpuStatus status;

    if (!ctx) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (ctx->runtime) return FLAT_MATH_GPU_CALC_OK;
    status = flat_math_gpu_runtime_create(&ctx->runtime, &device_info,
                                           ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (!flat_math_gpu_runtime_supports_int64(ctx->runtime))
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_pipeline_create(ctx->runtime, flat_math_gpu_reduce_i64_spv,
        flat_math_gpu_reduce_i64_spv_size, 3u, (uint32_t)sizeof(FlatMathGpuReduceI32Params),
        &ctx->pipeline, ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    status = flat_math_gpu_buffer_create(ctx->runtime, sizeof(uint32_t),
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &ctx->status_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_ir_validate_calc_width64_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        FlatSlotTypeKind int_kind,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);

    if (!node || !node->type_known) return FLAT_MATH_GPU_CALC_TYPE;

    if (calc_ir_op_is_aggregate_call(node->op)) {
        const FlatMathGpuIrNode *argument;
        int aggregate_length = -1;
        FlatMathGpuCalcErr length_err;

        if (in_aggregate_arg) return FLAT_MATH_GPU_CALC_TYPE;
        if (node->left < 0 || node->right >= 0) return FLAT_MATH_GPU_CALC_SYNTAX;
        argument = flat_math_gpu_ir_node(ir, (size_t)node->left);
        if (!argument || !argument->type_known || argument->type_kind != int_kind)
            return FLAT_MATH_GPU_CALC_UNSUPPORTED;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        length_err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type,
            &aggregate_length);
        if (length_err != FLAT_MATH_GPU_CALC_OK) return length_err;
        if (aggregate_length == 0 &&
            !calc_ir_op_allows_empty_aggregate_list(node->op))
            return FLAT_MATH_GPU_CALC_RANGE;
        return calc_ir_validate_calc_width64_step(ir, node->left, 1, int_kind, vars, var_count,
            var_names, pool, coll, var_slot_types, var_has_slot_type);
    }

    if (!in_aggregate_arg) {
        FlatMathGpuCalcErr err;
        if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
            node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
            if (node->left < 0 || node->right < 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            if (node->type_kind != int_kind)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            err = calc_ir_validate_calc_width64_step(ir, node->left, 0, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
            return calc_ir_validate_calc_width64_step(ir, node->right, 0, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
        }
        if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
            FlatValue coerced;
            char panic[64];
            if (flat_number_coerce_for_slot(&node->number_value, int_kind,
                    &coerced, panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            return FLAT_MATH_GPU_CALC_OK;
        }
        if (node->op == FLAT_MATH_GPU_IR_VARIABLE ||
            node->op == FLAT_MATH_GPU_IR_PATH) {
            char root_name[64];
            const char *tail = "";
            int vi;
            FlatValue resolved;
            FlatValue coerced;
            char panic[64];
            if (node->op == FLAT_MATH_GPU_IR_PATH) {
                FlatPathErr pe = FLAT_PATH_OK;
                const char *cursor;
                if (find_root(node->text, root_name, &tail) != 0)
                    return FLAT_MATH_GPU_CALC_SYNTAX;
                vi = flat_native_find_var(root_name, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
                cursor = tail;
                if (flat_path_read_suffixes(&cursor, &resolved, pool, coll,
                        (FlatValue *)vars, var_count, var_names, &pe) != 0)
                    return FLAT_MATH_GPU_CALC_TYPE;
            } else {
                vi = flat_native_find_var(node->text, var_count, var_names);
                if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
                resolved = vars[vi];
            }
            if (resolved.tag == VAL_LIST) return FLAT_MATH_GPU_CALC_TYPE;
            if (resolved.tag == VAL_NUMBER &&
                flat_number_coerce_for_slot(&resolved, int_kind, &coerced,
                    panic, sizeof panic) != 0)
                return FLAT_MATH_GPU_CALC_UNSUPPORTED;
            if (resolved.tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
            return FLAT_MATH_GPU_CALC_OK;
        }
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }

    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH ||
        node->op == FLAT_MATH_GPU_IR_NUMBER ||
        node->op == FLAT_MATH_GPU_IR_POS || node->op == FLAT_MATH_GPU_IR_NEG) {
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV ||
        node->op == FLAT_MATH_GPU_IR_MOD || node->op == FLAT_MATH_GPU_IR_FLOOR_MOD ||
        calc_ir_is_comparison(node->op)) {
        FlatMathGpuCalcErr err = FLAT_MATH_GPU_CALC_OK;
        if (node->left >= 0) {
            err = calc_ir_validate_calc_width64_step(ir, node->left, 1, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        if (node->right >= 0) {
            err = calc_ir_validate_calc_width64_step(ir, node->right, 1, int_kind, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type);
            if (err != FLAT_MATH_GPU_CALC_OK) return err;
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

static FlatMathGpuCalcErr calc_ir_validate_calc_s64_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width64_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_S64, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_ir_validate_calc_u64_step(
        const FlatMathGpuIr *ir, int index, int in_aggregate_arg,
        const FlatValue *vars, int var_count, const char (*var_names)[64],
        FlatStringPool *pool, FlatCollectionPool *coll,
        const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type) {
    return calc_ir_validate_calc_width64_step(ir, index, in_aggregate_arg,
        FLAT_SLOT_TYPE_U64, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type);
}

static FlatMathGpuCalcErr calc_i64_reduction_argument(
    CalcI64AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    FlatMathGpuReduceI32Op reduce_op, int nonempty_only,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, int64_t *out_value) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int vi = -1, length = 0, i, gpu_handled;
    uint32_t values_id = 0;
    FlatValue evaluated;
    uint32_t *input = NULL;
    uint32_t gpu_status = 0;
    int64_t result = 0;
    FlatMathGpuBuffer *input_buffer = NULL;
    FlatMathGpuStatus status;
    FlatMathGpuCalcErr err;
    uint64_t input_bytes;

    if (!ctx || !ir || !out_value || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || arg->type_kind != ctx->int_kind) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (arg->op == FLAT_MATH_GPU_IR_VARIABLE) {
        vi = flat_native_find_var(arg->text, var_count, var_names);
        if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
        if (vars[vi].tag != VAL_LIST || !var_has_slot_type || !var_slot_types ||
            !var_has_slot_type[vi] || !var_slot_types[vi].list_slot ||
            var_slot_types[vi].list_rank != 1 ||
            var_slot_types[vi].kind != ctx->int_kind) {
            if (type_panic && type_panic_sz)
                snprintf(type_panic, type_panic_sz, "%s", "type.calc.type");
            return FLAT_MATH_GPU_CALC_TYPE_STRICT;
        }
        values_id = vars[vi].u.coll_id;
    } else {
        memset(&evaluated, 0, sizeof evaluated);
        gpu_handled = calc_try_gpu_rpn64(ir, vars, var_count, var_names, pool, coll,
                                       &evaluated, arg_index);
        if (gpu_handled <= 0 || evaluated.tag != VAL_LIST) {
            return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
                   gpu_handled < 0 ? FLAT_MATH_GPU_CALC_RANGE :
                   FLAT_MATH_GPU_CALC_UNSUPPORTED;
        }
        values_id = evaluated.u.coll_id;
    }
    if (flat_list_len(coll, values_id, &length) != 0 || length < 0 ||
        (uint64_t)length > UINT32_MAX ||
        (size_t)length > (SIZE_MAX / (2u * sizeof(uint32_t))) - 1u)
        return FLAT_MATH_GPU_CALC_RANGE;
    if (length == 0 && (nonempty_only || reduce_op != FLAT_MATH_GPU_REDUCE_I32_SUM))
        return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_i64_agg_ctx_ensure(ctx);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    input_bytes = ((uint64_t)length * 2u + 1u) * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(ctx->runtime, input_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &input_buffer,
        ctx->error_text, sizeof ctx->error_text);
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    input = (uint32_t *)calloc((size_t)length * 2u + 1u, sizeof(uint32_t));
    if (!input) {
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_RANGE;
    }
    input[0] = (uint32_t)length;
    for (i = 0; i < length; ++i) {
        FlatValue value;
        uint64_t raw;
        if (flat_list_get(coll, values_id, i, &value) != 0 ||
            value.tag != VAL_NUMBER ||
            flat_number_stor(&value) != calc_ir_width64_num_stor(ctx->int_kind)) {
            free(input);
            flat_math_gpu_buffer_destroy(input_buffer);
            return FLAT_MATH_GPU_CALC_TYPE;
        }
        if (ctx->int_kind == FLAT_SLOT_TYPE_U64)
            raw = value.u.number.payload.u64;
        else
            raw = (uint64_t)value.u.number.payload.i64;
        input[(size_t)i * 2u + 1u] = (uint32_t)raw;
        input[(size_t)i * 2u + 2u] = (uint32_t)(raw >> 32);
    }
    gpu_status = 0u;
    if (flat_math_gpu_buffer_write(input_buffer, 0u, input, input_bytes,
            ctx->error_text, sizeof ctx->error_text) != FLAT_MATH_GPU_OK ||
        flat_math_gpu_buffer_write(ctx->status_buffer, 0u, &gpu_status,
            sizeof gpu_status, ctx->error_text, sizeof ctx->error_text) !=
            FLAT_MATH_GPU_OK) {
        free(input);
        flat_math_gpu_buffer_destroy(input_buffer);
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    free(input);
    status = flat_math_gpu_reduce_i64_dispatch(ctx->pipeline, input_buffer,
        ctx->status_buffer, (uint32_t)length, reduce_op,
        calc_ir_width64_reduce_is_unsigned(ctx->int_kind), &result, &gpu_status,
        ctx->error_text, sizeof ctx->error_text);
    flat_math_gpu_buffer_destroy(input_buffer);
    if (status == FLAT_MATH_GPU_ERROR_RANGE) return FLAT_MATH_GPU_CALC_RANGE;
    if (status != FLAT_MATH_GPU_OK) return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    if (gpu_status != 0u) return FLAT_MATH_GPU_CALC_RANGE;
    *out_value = result;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_i64_avg_argument(
    CalcI64AggCtx *ctx, const FlatMathGpuIr *ir, int arg_index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, int64_t *out_avg) {
    const FlatMathGpuIrNode *arg = flat_math_gpu_ir_node(ir, (size_t)arg_index);
    int length = -1;
    int64_t sum;
    FlatMathGpuCalcErr err;

    if (!out_avg || arg_index < 0) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (!arg || !arg->type_known || arg->type_kind != ctx->int_kind)
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    err = calc_ir_aggregate_lengths(ir, arg_index, vars, var_count, var_names,
        pool, coll, var_slot_types, var_has_slot_type, &length);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (length <= 0) return FLAT_MATH_GPU_CALC_RANGE;
    err = calc_i64_reduction_argument(ctx, ir, arg_index, FLAT_MATH_GPU_REDUCE_I32_SUM,
        1, vars, var_count, var_names, pool, coll, var_slot_types, var_has_slot_type,
        type_panic, type_panic_sz, &sum);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    if (ctx->int_kind == FLAT_SLOT_TYPE_U64) {
        *out_avg = (int64_t)(uint64_t)((uint64_t)(uint64_t)sum / (uint64_t)length);
        return FLAT_MATH_GPU_CALC_OK;
    }
    *out_avg = sum / (int64_t)length;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_width64_set_out_i64(
        FlatValue *out, FlatSlotTypeKind int_kind, int64_t raw) {
    memset(out, 0, sizeof *out);
    if (int_kind == FLAT_SLOT_TYPE_U64) {
        if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_U64,
                (uint64_t)(uint64_t)raw, 0, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64, 0, raw, 0.0) != 0)
        return FLAT_MATH_GPU_CALC_RANGE;
    return FLAT_MATH_GPU_CALC_OK;
}

static FlatMathGpuCalcErr calc_width64_scalar_as_i64(
        FlatSlotTypeKind int_kind, const FlatValue *value, int64_t *out) {
    FlatValue coerced;
    char panic[64];
    const FlatValue *use = value;
    if (!value || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (value->tag != VAL_NUMBER) return FLAT_MATH_GPU_CALC_TYPE;
    if (flat_number_stor(value) != calc_ir_width64_num_stor(int_kind)) {
        if (flat_number_coerce_for_slot(value, int_kind, &coerced,
                panic, sizeof panic) != 0)
            return FLAT_MATH_GPU_CALC_TYPE;
        use = &coerced;
    }
    if (int_kind == FLAT_SLOT_TYPE_U64)
        *out = (int64_t)use->u.number.payload.u64;
    else
        *out = use->u.number.payload.i64;
    return FLAT_MATH_GPU_CALC_OK;
}

static int calc_s64_add_would_overflow(int64_t a, int64_t b) {
    if (b > 0 && a > INT64_MAX - b) return 1;
    if (b < 0 && a < INT64_MIN - b) return 1;
    return 0;
}

static int calc_s64_sub_would_underflow(int64_t a, int64_t b) {
    if (b < 0 && a > INT64_MAX + b) return 1;
    if (b > 0 && a < INT64_MIN + b) return 1;
    return 0;
}

static int calc_s64_mul_would_overflow(int64_t a, int64_t b) {
    if (a > 0) {
        if (b > 0 && a > INT64_MAX / b) return 1;
        if (b < 0 && b < INT64_MIN / a) return 1;
    } else if (a < 0) {
        if (b > 0 && a < INT64_MIN / b) return 1;
        if (b < 0 && b < INT64_MAX / a) return 1;
    }
    return 0;
}

static FlatMathGpuCalcErr calc_eval_calc_i64_node(
    CalcI64AggCtx *ctx, const FlatMathGpuIr *ir, int index,
    const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll,
    const FlatSlotType *var_slot_types, const uint8_t *var_has_slot_type,
    char *type_panic, size_t type_panic_sz, FlatValue *out) {
    const FlatMathGpuIrNode *node = flat_math_gpu_ir_node(ir, (size_t)index);
    FlatMathGpuCalcErr err;

    if (!node || !out) return FLAT_MATH_GPU_CALC_SYNTAX;
    if (calc_ir_op_is_f32_reduction(node->op)) {
        int64_t reduced;
        err = calc_i64_reduction_argument(ctx, ir, node->left,
            calc_ir_reduction_op_i32(node->op), 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &reduced);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        return calc_width64_set_out_i64(out, ctx->int_kind, reduced);
    }
    if (calc_ir_op_is_avg(node->op)) {
        int64_t avg;
        err = calc_i64_avg_argument(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &avg);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        return calc_width64_set_out_i64(out, ctx->int_kind, avg);
    }
    if (node->op == FLAT_MATH_GPU_IR_CALL_COUNT) {
        int aggregate_length = -1;
        if (!calc_ir_subtree_has_list(ir, node->left, vars, var_count,
                var_names, pool, coll))
            return FLAT_MATH_GPU_CALC_TYPE;
        err = calc_ir_aggregate_lengths(ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type, &aggregate_length);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (aggregate_length < 0) aggregate_length = 0;
        memset(out, 0, sizeof *out);
        if (flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64, 0,
                (int64_t)aggregate_length, 0.0) != 0)
            return FLAT_MATH_GPU_CALC_RANGE;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_NUMBER) {
        memset(out, 0, sizeof *out);
        *out = node->number_value;
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_VARIABLE || node->op == FLAT_MATH_GPU_IR_PATH) {
        char root_name[64];
        const char *tail = "";
        int vi;
        FlatPathErr pe = FLAT_PATH_OK;
        const char *cursor;
        if (node->op == FLAT_MATH_GPU_IR_PATH) {
            if (find_root(node->text, root_name, &tail) != 0)
                return FLAT_MATH_GPU_CALC_SYNTAX;
            vi = flat_native_find_var(root_name, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
            cursor = tail;
            if (flat_path_read_suffixes(&cursor, out, pool, coll, (FlatValue *)vars,
                    var_count, var_names, &pe) != 0)
                return FLAT_MATH_GPU_CALC_TYPE;
        } else {
            vi = flat_native_find_var(node->text, var_count, var_names);
            if (vi < 0) return FLAT_MATH_GPU_CALC_UNKNOWN_VAR;
            *out = vars[vi];
        }
        return FLAT_MATH_GPU_CALC_OK;
    }
    if (node->op == FLAT_MATH_GPU_IR_ADD || node->op == FLAT_MATH_GPU_IR_SUB ||
        node->op == FLAT_MATH_GPU_IR_MUL || node->op == FLAT_MATH_GPU_IR_DIV) {
        FlatValue left_value, right_value;
        int64_t left, right, res;
        err = calc_eval_calc_i64_node(ctx, ir, node->left, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &left_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        err = calc_eval_calc_i64_node(ctx, ir, node->right, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &right_value);
        if (err != FLAT_MATH_GPU_CALC_OK) return err;
        if (calc_width64_scalar_as_i64(ctx->int_kind, &left_value, &left) !=
                FLAT_MATH_GPU_CALC_OK ||
            calc_width64_scalar_as_i64(ctx->int_kind, &right_value, &right) !=
                FLAT_MATH_GPU_CALC_OK)
            return FLAT_MATH_GPU_CALC_TYPE;
        if (ctx->int_kind == FLAT_SLOT_TYPE_U64) {
            uint64_t ul = (uint64_t)left, ur = (uint64_t)right, res_u;
            if (node->op == FLAT_MATH_GPU_IR_ADD) {
                if (ul > UINT64_MAX - ur) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = ul + ur;
            } else if (node->op == FLAT_MATH_GPU_IR_SUB) {
                if (ur > ul) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = ul - ur;
            } else if (node->op == FLAT_MATH_GPU_IR_MUL) {
                if (ur != 0u && ul > UINT64_MAX / ur) return FLAT_MATH_GPU_CALC_RANGE;
                res_u = ul * ur;
            } else {
                if (ur == 0u) return FLAT_MATH_GPU_CALC_DIVZERO;
                res_u = ul / ur;
            }
            return calc_width64_set_out_i64(out, ctx->int_kind, (int64_t)res_u);
        }
        if (node->op == FLAT_MATH_GPU_IR_ADD) {
            if (calc_s64_add_would_overflow(left, right)) return FLAT_MATH_GPU_CALC_RANGE;
            res = left + right;
        } else if (node->op == FLAT_MATH_GPU_IR_SUB) {
            if (calc_s64_sub_would_underflow(left, right)) return FLAT_MATH_GPU_CALC_RANGE;
            res = left - right;
        } else if (node->op == FLAT_MATH_GPU_IR_MUL) {
            if (calc_s64_mul_would_overflow(left, right)) return FLAT_MATH_GPU_CALC_RANGE;
            res = left * right;
        } else {
            if (right == 0) return FLAT_MATH_GPU_CALC_DIVZERO;
            res = left / right;
        }
        return calc_width64_set_out_i64(out, ctx->int_kind, res);
    }
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

/* Scalar aggregate expressions: F32/F64/S32/U32/S64/U64 with composed scalar glue. */
FlatMathGpuCalcErr flat_math_gpu_calc_eval(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, FlatValue *out, char *type_panic,
    size_t type_panic_sz) {
    FlatMathGpuIr *ir = NULL;
    const FlatMathGpuIrNode *root;
    CalcF32AggCtx agg_f32;
    CalcF64AggCtx agg_f64;
    CalcI32AggCtx agg_i32;
    CalcI64AggCtx agg_i64;
    FlatSlotTypeKind scalar_kind;
    FlatValue result;
    FlatMathGpuCalcErr err;
    int root_index;
    int use_f64 = 0, use_i32 = 0, use_i64 = 0;

    if (!expr || !vars || !var_names || !pool || !coll || !out)
        return FLAT_MATH_GPU_CALC_SYNTAX;
    memset(&agg_f32, 0, sizeof agg_f32);
    memset(&agg_f64, 0, sizeof agg_f64);
    memset(&agg_i32, 0, sizeof agg_i32);
    memset(&agg_i64, 0, sizeof agg_i64);
    err = calc_parse(expr, &ir);
    if (err != FLAT_MATH_GPU_CALC_OK) goto done;
    err = calc_ir_resolve_types(ir, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type, 0, type_panic, type_panic_sz);
    if (err != FLAT_MATH_GPU_CALC_OK) goto done;
    calc_ir_fixup_aggregate_scalar_glue(ir);
    root_index = flat_math_gpu_ir_root(ir);
    scalar_kind = calc_ir_calc_aggregate_scalar_kind(ir, root_index);
    if (scalar_kind == FLAT_SLOT_TYPE_F64) {
        use_f64 = 1;
        err = calc_ir_validate_calc_f64_step(ir, root_index, 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type);
    } else if (calc_ir_kind_is_width32_reduce_domain(scalar_kind)) {
        use_i32 = 1;
        agg_i32.int_kind = scalar_kind;
        switch (scalar_kind) {
        case FLAT_SLOT_TYPE_U8:
            err = calc_ir_validate_calc_u8_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        case FLAT_SLOT_TYPE_S8:
            err = calc_ir_validate_calc_s8_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        case FLAT_SLOT_TYPE_U16:
            err = calc_ir_validate_calc_u16_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        case FLAT_SLOT_TYPE_S16:
            err = calc_ir_validate_calc_s16_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        case FLAT_SLOT_TYPE_U32:
            err = calc_ir_validate_calc_u32_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        default:
            err = calc_ir_validate_calc_i32_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
            break;
        }
    } else if (calc_ir_kind_is_width64_reduce_domain(scalar_kind)) {
        use_i64 = 1;
        agg_i64.int_kind = scalar_kind;
        if (scalar_kind == FLAT_SLOT_TYPE_U64)
            err = calc_ir_validate_calc_u64_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
        else
            err = calc_ir_validate_calc_s64_step(ir, root_index, 0, vars, var_count, var_names,
                pool, coll, var_slot_types, var_has_slot_type);
    } else if (scalar_kind == FLAT_SLOT_TYPE_F32) {
        err = calc_ir_validate_calc_f32_step(ir, root_index, 0, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type);
    } else
        err = FLAT_MATH_GPU_CALC_TYPE;
    if (err != FLAT_MATH_GPU_CALC_OK) goto done;
    root = flat_math_gpu_ir_node(ir, (size_t)root_index);
    if (!root) {
        err = FLAT_MATH_GPU_CALC_SYNTAX;
        goto done;
    }
    if (use_f64) {
        if (root->type_kind != FLAT_SLOT_TYPE_F64 &&
            root->type_kind != FLAT_SLOT_TYPE_S64) {
            err = FLAT_MATH_GPU_CALC_UNSUPPORTED;
            goto done;
        }
    } else if (use_i32) {
        if (root->type_kind != FLAT_SLOT_TYPE_S8 &&
            root->type_kind != FLAT_SLOT_TYPE_U8 &&
            root->type_kind != FLAT_SLOT_TYPE_S16 &&
            root->type_kind != FLAT_SLOT_TYPE_U16 &&
            root->type_kind != FLAT_SLOT_TYPE_S32 &&
            root->type_kind != FLAT_SLOT_TYPE_U32 &&
            root->type_kind != FLAT_SLOT_TYPE_S64) {
            err = FLAT_MATH_GPU_CALC_UNSUPPORTED;
            goto done;
        }
        if (agg_i32.int_kind == FLAT_SLOT_TYPE_NONE)
            agg_i32.int_kind = FLAT_SLOT_TYPE_S32;
    } else if (use_i64) {
        if (root->type_kind != FLAT_SLOT_TYPE_S64 &&
            root->type_kind != FLAT_SLOT_TYPE_U64) {
            err = FLAT_MATH_GPU_CALC_UNSUPPORTED;
            goto done;
        }
        if (agg_i64.int_kind == FLAT_SLOT_TYPE_NONE)
            agg_i64.int_kind = FLAT_SLOT_TYPE_S64;
    } else if (root->type_kind != FLAT_SLOT_TYPE_F32 &&
               root->type_kind != FLAT_SLOT_TYPE_S64) {
        err = FLAT_MATH_GPU_CALC_UNSUPPORTED;
        goto done;
    }
    memset(&result, 0, sizeof result);
    if (use_f64) {
        err = calc_eval_calc_f64_node(&agg_f64, ir, root_index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &result);
    } else if (use_i64) {
        err = calc_eval_calc_i64_node(&agg_i64, ir, root_index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &result);
    } else if (use_i32) {
        err = calc_eval_calc_i32_node(&agg_i32, ir, root_index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &result);
    } else {
        err = calc_eval_calc_f32_node(&agg_f32, ir, root_index, vars, var_count, var_names,
            pool, coll, var_slot_types, var_has_slot_type,
            type_panic, type_panic_sz, &result);
    }
    if (err != FLAT_MATH_GPU_CALC_OK) goto done;
    *out = result;
    err = FLAT_MATH_GPU_CALC_OK;

done:
    if (use_f64)
        calc_f64_agg_ctx_destroy(&agg_f64);
    else if (use_i64)
        calc_i64_agg_ctx_destroy(&agg_i64);
    else if (use_i32)
        calc_i32_agg_ctx_destroy(&agg_i32);
    else
        calc_f32_agg_ctx_destroy(&agg_f32);
    flat_math_gpu_ir_destroy(ir);
    return err;
}

FlatMathGpuCalcErr flat_math_gpu_calc_eval_list_lossy(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, int lossy, FlatValue *out,
    char *type_panic, size_t type_panic_sz) {
    FlatMathGpuIr *ir = NULL;
    FlatMathGpuCalcErr err;
    int length = 0;

    if (!expr || !vars || !var_names || !pool || !coll || !out)
        return FLAT_MATH_GPU_CALC_SYNTAX;
    err = calc_parse(expr, &ir);
    if (err != FLAT_MATH_GPU_CALC_OK) return err;
    err = calc_ir_resolve_types(ir, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type, lossy, type_panic, type_panic_sz);
    if (err != FLAT_MATH_GPU_CALC_OK) {
        flat_math_gpu_ir_destroy(ir);
        return err;
    }
    /* Aggregate calls produce a scalar, not a list. Keep them out of the
     * calc_list execution path; the scalar calc() entry point will consume
     * this typed IR and build per-reduction list-length plans. */
    if (calc_ir_has_aggregate(ir)) {
        flat_math_gpu_ir_destroy(ir);
        return FLAT_MATH_GPU_CALC_UNSUPPORTED;
    }
    {
        int filter_root = flat_math_gpu_ir_root(ir);
        const FlatMathGpuIrNode *filter_node = filter_root >= 0 ?
            flat_math_gpu_ir_node(ir, (size_t)filter_root) : NULL;
        if (filter_node && filter_node->op == FLAT_MATH_GPU_IR_CALL_FILTER) {
            err = calc_materialize_filter_f32_list(ir, filter_root, vars, var_count,
                var_names, pool, coll, var_slot_types, var_has_slot_type,
                type_panic, type_panic_sz, out);
            flat_math_gpu_ir_destroy(ir);
            return err;
        }
    }
    err = calc_list_length(ir, vars, var_count, var_names, pool, coll,
        var_slot_types, var_has_slot_type, &length, type_panic, type_panic_sz);
    if (err != FLAT_MATH_GPU_CALC_OK) {
        flat_math_gpu_ir_destroy(ir);
        return err;
    }
    if (length == 0) {
        uint32_t empty_id;
        if (flat_list_build(coll, pool, NULL, 0, &empty_id) != 0) {
            flat_math_gpu_ir_destroy(ir);
            return FLAT_MATH_GPU_CALC_RANGE;
        }
        flat_value_set_list(out, empty_id);
        flat_math_gpu_ir_destroy(ir);
        return FLAT_MATH_GPU_CALC_OK;
    }
    {
        int gpu_handled = calc_try_gpu_rpn(ir, vars, var_count, var_names,
                                               pool, coll, out, -1);
        if (gpu_handled == 0)
            gpu_handled = calc_try_gpu_s32_ir(ir, vars, var_count, var_names,
                                              pool, coll, out);
        if (gpu_handled > 0) {
            flat_math_gpu_ir_destroy(ir);
            return FLAT_MATH_GPU_CALC_OK;
        }
        if (gpu_handled < 0) {
            flat_math_gpu_ir_destroy(ir);
            return gpu_handled == -2 ? FLAT_MATH_GPU_CALC_DIVZERO :
                   FLAT_MATH_GPU_CALC_RANGE;
        }
    }
    /* No CPU fallback: unsupported expressions must remain visible as GPU gaps. */
    flat_math_gpu_ir_destroy(ir);
    return FLAT_MATH_GPU_CALC_UNSUPPORTED;
}

/* Backward-compatible exact mode: precision-losing integer-to-f64 promotion is rejected. */
FlatMathGpuCalcErr flat_math_gpu_calc_eval_list(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, FlatValue *out, char *type_panic, size_t type_panic_sz) {
    return flat_math_gpu_calc_eval_list_lossy(
        expr, vars, var_count, var_names, pool, coll, var_slot_types,
        var_has_slot_type, 0, out, type_panic, type_panic_sz);
}
