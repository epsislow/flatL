#ifndef FLAT_MATH_GPU_CALC_H
#define FLAT_MATH_GPU_CALC_H

#include "flat_value.h"
#include "flat_slot_type.h"

#include <stddef.h>

typedef enum {
    FLAT_MATH_GPU_CALC_OK = 0,
    FLAT_MATH_GPU_CALC_SYNTAX,
    FLAT_MATH_GPU_CALC_UNKNOWN_VAR,
    FLAT_MATH_GPU_CALC_TYPE,
    FLAT_MATH_GPU_CALC_DIVZERO,
    FLAT_MATH_GPU_CALC_RANGE,
    FLAT_MATH_GPU_CALC_TYPE_STRICT,
    FLAT_MATH_GPU_CALC_UNSUPPORTED
} FlatMathGpuCalcErr;

/* Writes a stable math_gpu.calc.* panic sub-reason into buf when sized. */
const char *flat_math_gpu_calc_reason(FlatMathGpuCalcErr err, char *buf, size_t buf_sz);

/*
 * Evaluate an arithmetic expression using the independent math_gpu parser.
 * This initial evaluator intentionally mirrors math.calc() semantics while
 * keeping its implementation and future GPU-specific evolution independent.
 */
FlatMathGpuCalcErr flat_math_gpu_calc_eval(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, double *out);

/* Evaluate a list expression with one parsed IR and equal-length numeric list inputs.
 * Scalar variables are constants; at least one referenced list variable is required. */
FlatMathGpuCalcErr flat_math_gpu_calc_eval_list(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, FlatValue *out, char *type_panic, size_t type_panic_sz);

/*
 * List evaluator with an explicit precision-loss policy for integer-to-f64 promotion.
 * When lossy is zero, values not exactly representable as f64 are rejected.
 * When nonzero, those promotions are allowed. Integer arithmetic overflow remains
 * an error in either mode.
 */
FlatMathGpuCalcErr flat_math_gpu_calc_eval_list_lossy(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, int lossy, FlatValue *out,
    char *type_panic, size_t type_panic_sz);

/* Strict variant: enforces the same homogeneous numeric slot contracts as math.calc(). */
FlatMathGpuCalcErr flat_math_gpu_calc_eval_strict(
    const char *expr, const FlatValue *vars, int var_count, const char (*var_names)[64],
    FlatStringPool *pool, FlatCollectionPool *coll, const FlatSlotType *var_slot_types,
    const uint8_t *var_has_slot_type, double *out, char *type_panic, size_t type_panic_sz);

#endif
