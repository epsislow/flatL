#include "fb_v7_code.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    static const uint8_t name_x[] = "x";
    static const uint8_t name_alias[] = "alias";
    FlatFbV7CodeBlock block = {0, 0, 6, 0};
    FlatFbV7CodeInstruction ins[6] = {
        {FB7_OP_VALUE_DEF, 0, 0, 1, 0, 1},
        {FB7_OP_VALUE_USE, 0, 1, 1, 0, 2},
        {FB7_OP_BIND_NAME, 0, 2, 2, 0, 3},
        {FB7_OP_VALUE_DEF, 0, 4, 1, 0, 4},
        {FB7_OP_BIND_NAME, 0, 5, 2, 0, 5},
        {FB7_OP_UNBIND_NAME, 0, 7, 1, 0, 6}
    };
    FlatFbV7CodeOperand ops[8] = {
        {FB7_OPERAND_VALUE_ID, 0, 0, 0, 0},
        {FB7_OPERAND_VALUE_ID, 0, 0, 0, 0},
        {FB7_OPERAND_NAME, 0, 0, 0, 0},
        {FB7_OPERAND_VALUE_ID, 0, 0, 0, 0},
        {FB7_OPERAND_VALUE_ID, 0, 0, 1, 0},
        {FB7_OPERAND_NAME, 0, 0, 1, 0},
        {FB7_OPERAND_VALUE_ID, 0, 0, 1, 0},
        {FB7_OPERAND_NAME, 0, 0, 0, 0}
    };
    FlatFbV7CodeConstant constants[2] = {
        {FB7_CONST_UTF8, 0, 0, name_x, 1},
        {FB7_CONST_UTF8, 0, 0, name_alias, 5}
    };
    FlatFbV7Code model;
    FlatFbV7CodeView view;
    uint8_t *bytes = NULL;
    size_t len = 0;

    memset(&model, 0, sizeof(model));
    model.block_count = 1; model.instruction_count = 6; model.operand_count = 8;
    model.constant_count = 2; model.blocks = &block; model.instructions = ins;
    model.operands = ops; model.constants = constants;

    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == 0);
    assert(bytes != NULL && len > FLAT_FB_V7_CODE_HEADER_SIZE);
    memset(&view, 0, sizeof(view));
    assert(flat_fb_v7_parse_code_v2(bytes, len, &view) == 0);
    assert(view.code.instructions[0].opcode == FB7_OP_VALUE_DEF);
    assert(view.code.operands[4].value == 1);
    flat_fb_v7_free_code(&view);

    /* A v1 parser must not silently accept the v2 schema. */
    assert(flat_fb_v7_parse_code(bytes, len, &view) == -1);

    free(bytes); bytes = NULL;

    /* Duplicate and non-monotonic definitions are rejected. */
    ops[4].value = 0;
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == -1);
    ops[4].value = 1;

    /* A reference before its definition is rejected. */
    ins[0].opcode = FB7_OP_VALUE_USE;
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == -1);
    ins[0].opcode = FB7_OP_VALUE_DEF;

    /* Binding to an undefined identity and empty names are rejected. */
    ops[6].value = 9;
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == -1);
    ops[6].value = 1;
    constants[0].length = 0;
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == -1);
    constants[0].length = 1;

    /* Rebinding an active name is legal; it replaces only that name mapping. */
    ops[5].value = 0; /* bind x again instead of binding alias */
    ops[7].value = 0; /* unbind x after the rebind */
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == 0);
    free(bytes); bytes = NULL;

    /* Unbinding a name that is not active is rejected. */
    ops[7].value = 1; /* alias was never bound in this sequence */
    assert(flat_fb_v7_encode_code_v2(&model, &bytes, &len) == -1);
    ops[5].value = 1;
    ops[7].value = 1;

    return 0;
}
