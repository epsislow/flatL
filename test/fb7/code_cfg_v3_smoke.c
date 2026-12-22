#include "fb_v7_code.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    static const uint8_t payload[] = "cfg";
    FlatFbV7CodeConstant constants[1] = {{FB7_CONST_UTF8, 0, 0, payload, 3}};
    FlatFbV7CodeBlock blocks[4] = {
        {0, 0, 1, 0}, {1, 1, 1, 0}, {2, 2, 1, 0}, {3, 3, 1, 0}
    };
    FlatFbV7CodeInstruction instructions[4] = {
        {FB7_OP_VALUE_DEF, 0, 0, 1, 0, 1},
        {FB7_OP_VALUE_USE, 0, 1, 1, 0, 2},
        {FB7_OP_RETURN, 0, 2, 0, 0, 3},
        {FB7_OP_RETURN, 0, 2, 0, 0, 4}
    };
    FlatFbV7CodeOperand operands[2] = {
        {FB7_OPERAND_VALUE_ID, 0, 0, 0, 0},
        {FB7_OPERAND_VALUE_ID, 0, 0, 0, 0}
    };
    FlatFbV7CodeBlockCFG cfg[4] = {
        {0, 1, FB7_CFG_TERM_JUMP, 0},
        {1, 2, FB7_CFG_TERM_BRANCH, 0},
        {3, 0, FB7_CFG_TERM_RETURN, 0},
        {3, 0, FB7_CFG_TERM_RETURN, 0}
    };
    uint32_t successors[3] = {1, 2, 3};
    FlatFbV7Code model;
    FlatFbV7CodeView view;
    uint8_t *bytes = NULL;
    size_t len = 0;

    memset(&model, 0, sizeof(model));
    model.block_count = 4; model.instruction_count = 4; model.operand_count = 2; model.constant_count = 1;
    model.blocks = blocks; model.instructions = instructions; model.operands = operands; model.constants = constants;
    model.successor_count = 3; model.block_cfg = cfg; model.successors = successors;

    assert(flat_fb_v7_encode_code_v3(&model, &bytes, &len) == 0);
    assert(bytes && len > FLAT_FB_V7_CODE_V3_HEADER_SIZE);
    memset(&view, 0, sizeof(view));
    assert(flat_fb_v7_parse_code_v3(bytes, len, &view) == 0);
    assert(view.code.block_count == 4);
    assert(view.code.constant_count == 1 && view.code.constants[0].length == 3);
    assert(memcmp(view.code.constants[0].data, payload, 3) == 0);
    assert(view.code.successor_count == 3);
    assert(view.code.successors[0] == 1 && view.code.successors[1] == 2 && view.code.successors[2] == 3);
    assert(view.code.block_cfg[1].terminator == FB7_CFG_TERM_BRANCH);
    flat_fb_v7_free_code(&view);

    /* A CODE v2 parser must not silently accept the new v3 header/layout. */
    assert(flat_fb_v7_parse_code_v2(bytes, len, &view) == -1);
    free(bytes); bytes = NULL;

    /* Terminator arity and successor ranges are part of the v3 contract. */
    cfg[1].successor_count = 1;
    assert(flat_fb_v7_encode_code_v3(&model, &bytes, &len) == -1);
    cfg[1].successor_count = 2;
    successors[2] = 9;
    assert(flat_fb_v7_encode_code_v3(&model, &bytes, &len) == -1);
    successors[2] = 3;
    /* Back-edges, including a self-loop, are valid CFG edges. */
    successors[0] = 0;
    assert(flat_fb_v7_encode_code_v3(&model, &bytes, &len) == 0);
    free(bytes); bytes = NULL;
    successors[0] = 1;

    /* Reject malformed successor metadata from an otherwise valid payload. */
    assert(flat_fb_v7_encode_code_v3(&model, &bytes, &len) == 0);
    /* successor array begins at header offset +48; first edge is block 0 -> 1 */
    /* Corrupt the branch arity in block 1 (block table starts at 56, 24 bytes each). */
    bytes[56 + 24 + 20] = 1;
    bytes[56 + 24 + 21] = 0;
    assert(flat_fb_v7_parse_code_v3(bytes, len, &view) == -1);
    free(bytes);
    return 0;
}
