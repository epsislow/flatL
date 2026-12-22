#include "fb_v7_code.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void) {
    static const uint8_t text[] = "dense-value";
    static const uint8_t i64_bytes[8] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x80};
    FlatFbV7CodeBlock blocks[2] = {{0, 0, 2, 0}, {1, 2, 1, 0}};
    FlatFbV7CodeInstruction ins[3] = {
        {FB7_OP_ASSIGN, 0, 0, 3, 0, 11},
        {FB7_OP_GUARD, 0, 3, 1, 0, 12},
        {FB7_OP_RETURN, 0, 4, 0, 0, 20}
    };
    FlatFbV7CodeOperand ops[4] = {
        {FB7_OPERAND_CONST, 0, 0, 0, 0},
        {FB7_OPERAND_I64, 0, 0, UINT64_C(0x8000000000000000), 0},
        {FB7_OPERAND_NAME, 0, 0, 0, 0},
        {FB7_OPERAND_BLOCK, 0, 0, 1, 0}
    };
    FlatFbV7CodeConstant constants[2] = {
        {FB7_CONST_UTF8, 0, 0, text, (uint32_t)(sizeof(text) - 1)},
        {FB7_CONST_I64, 0, 0, i64_bytes, sizeof(i64_bytes)}
    };
    FlatFbV7Code model;
    FlatFbV7CodeView view;
    uint8_t *bytes = NULL, *bad;
    size_t len = 0;
    memset(&model, 0, sizeof(model));
    model.block_count = 2; model.instruction_count = 3; model.operand_count = 4; model.constant_count = 2;
    model.blocks = blocks; model.instructions = ins; model.operands = ops; model.constants = constants;
    assert(flat_fb_v7_encode_code(&model, &bytes, &len) == 0);
    assert(bytes && len > FLAT_FB_V7_CODE_HEADER_SIZE);
    memset(&view, 0, sizeof(view));
    assert(flat_fb_v7_parse_code(bytes, len, &view) == 0);
    assert(view.code.block_count == 2 && view.code.instruction_count == 3);
    assert(view.code.operand_count == 4 && view.code.constant_count == 2);
    assert(view.code.blocks[1].first_instruction == 2);
    assert(view.code.instructions[1].opcode == FB7_OP_GUARD);
    assert(view.code.operands[1].value == UINT64_C(0x8000000000000000));
    assert(view.code.operands[2].kind == FB7_OPERAND_NAME);
    assert(view.code.constants[0].length == sizeof(text) - 1);
    assert(memcmp(view.code.constants[0].data, text, sizeof(text) - 1) == 0);
    flat_fb_v7_free_code(&view);

    /* Reject noncanonical table offsets, invalid references, and trailing data. */
    bad = (uint8_t *)malloc(len + 1); assert(bad != NULL);
    memcpy(bad, bytes, len); put32(bad + 24, FLAT_FB_V7_CODE_HEADER_SIZE + 1);
    assert(flat_fb_v7_parse_code(bad, len, &view) == -1);
    memcpy(bad, bytes, len); put32(bad + 8, 0);
    assert(flat_fb_v7_parse_code(bad, len, &view) == -1);
    memcpy(bad, bytes, len); put32(bad + 40, (uint32_t)(len + 1));
    assert(flat_fb_v7_parse_code(bad, len, &view) == -1);
    memcpy(bad, bytes, len); bad[len] = 0;
    assert(flat_fb_v7_parse_code(bad, len + 1, &view) == -1);
    memcpy(bad, bytes, len);
    {
        uint32_t data_off = get32(bad + 40);
        bad[data_off] = 0xff; /* invalid UTF-8 in the first string constant */
        assert(flat_fb_v7_parse_code(bad, len, &view) == -1);
    }
    free(bad); free(bytes);

    /* Encoder rejects an out-of-range constant reference and noncanonical block map. */
    ops[0].value = 9;
    assert(flat_fb_v7_encode_code(&model, &bytes, &len) == -1);
    ops[0].value = 0; blocks[1].first_instruction = 1;
    assert(flat_fb_v7_encode_code(&model, &bytes, &len) == -1);
    blocks[1].first_instruction = 2;
    ops[2].kind = FB7_OPERAND_NAME; ops[2].value = 1; /* I64 is not a name constant. */
    assert(flat_fb_v7_encode_code(&model, &bytes, &len) == -1);
    ops[2].value = 0; ops[3].value = 2; /* invalid block reference */
    assert(flat_fb_v7_encode_code(&model, &bytes, &len) == -1);
    return 0;
}
