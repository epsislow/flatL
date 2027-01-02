#ifndef FLAT_MATH_GPU_IR_H
#define FLAT_MATH_GPU_IR_H

#include <stddef.h>
#include <stdint.h>
#include "flat_slot_type.h"

typedef struct FlatMathGpuIr FlatMathGpuIr;

typedef enum {
    FLAT_MATH_GPU_IR_NUMBER = 1,
    FLAT_MATH_GPU_IR_VARIABLE,
    FLAT_MATH_GPU_IR_PATH,
    FLAT_MATH_GPU_IR_POS,
    FLAT_MATH_GPU_IR_NEG,
    FLAT_MATH_GPU_IR_ADD,
    FLAT_MATH_GPU_IR_SUB,
    FLAT_MATH_GPU_IR_MUL,
    FLAT_MATH_GPU_IR_DIV,
    FLAT_MATH_GPU_IR_MOD,
    FLAT_MATH_GPU_IR_FLOOR_MOD,
    FLAT_MATH_GPU_IR_POW,
    FLAT_MATH_GPU_IR_LT,
    FLAT_MATH_GPU_IR_LE,
    FLAT_MATH_GPU_IR_GT,
    FLAT_MATH_GPU_IR_GE,
    FLAT_MATH_GPU_IR_EQ,
    FLAT_MATH_GPU_IR_NE,
    FLAT_MATH_GPU_IR_CALL_SUM,
    FLAT_MATH_GPU_IR_CALL_COUNT,
    FLAT_MATH_GPU_IR_CALL_MIN,
    FLAT_MATH_GPU_IR_CALL_MAX,
    FLAT_MATH_GPU_IR_CALL_AVG,
    FLAT_MATH_GPU_IR_CALL_FILTER
} FlatMathGpuIrOp;

typedef struct {
    FlatMathGpuIrOp op;
    int left;
    int right;
    double number; /* compatibility view; typed evaluators must use number_value */
    FlatValue number_value; /* exact FlatL numeric literal representation */
    FlatSlotTypeKind type_kind; /* resolved FlatL value type when type_known is set */
    uint8_t type_known;
    uint8_t type_explicit; /* numeric literal carries an explicit :type suffix */
    const char *text;
} FlatMathGpuIrNode;

typedef enum {
    FLAT_MATH_GPU_IR_OK = 0,
    FLAT_MATH_GPU_IR_SYNTAX,
    FLAT_MATH_GPU_IR_RANGE,
    FLAT_MATH_GPU_IR_MEMORY
} FlatMathGpuIrErr;

/* Parse syntax only. Variable and object-path values are not resolved. */
FlatMathGpuIrErr flat_math_gpu_ir_parse(const char *expr, FlatMathGpuIr **out);
void flat_math_gpu_ir_destroy(FlatMathGpuIr *ir);
size_t flat_math_gpu_ir_node_count(const FlatMathGpuIr *ir);
int flat_math_gpu_ir_root(const FlatMathGpuIr *ir);
const FlatMathGpuIrNode *flat_math_gpu_ir_node(const FlatMathGpuIr *ir, size_t index);
/* Attach resolved FlatL type metadata to a parsed node. */
int flat_math_gpu_ir_set_node_type(FlatMathGpuIr *ir, size_t index, FlatSlotTypeKind kind);
/* Contextually coerce an unsuffixed integer literal when exactly representable. */
int flat_math_gpu_ir_coerce_unsuffixed_integer(FlatMathGpuIr *ir, size_t index,
                                               FlatSlotTypeKind kind);

#endif
