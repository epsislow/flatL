#ifndef FB_V7_CODE_H
#define FB_V7_CODE_H

#include <stddef.h>
#include <stdint.h>

#define FLAT_FB_V7_CODE_MAGIC "C7OD"
#define FLAT_FB_V7_CODE_VERSION 1u
#define FLAT_FB_V7_CODE_VERSION_2 2u
#define FLAT_FB_V7_CODE_VERSION_3 3u
#define FLAT_FB_V7_CODE_V3_HEADER_SIZE 56u
#define FLAT_FB_V7_CODE_V3_BLOCK_SIZE 24u
#define FLAT_FB_V7_CODE_HEADER_SIZE 48u
#define FLAT_FB_V7_CODE_BLOCK_SIZE 16u
#define FLAT_FB_V7_CODE_INSTR_SIZE 16u
#define FLAT_FB_V7_CODE_OPERAND_SIZE 16u
#define FLAT_FB_V7_CODE_CONST_SIZE 16u

/* Semantic FB7 opcodes. These are deliberately independent of legacy OP_* bytes. */
typedef enum {
    FB7_OP_ASSIGN = 1, FB7_OP_GUARD, FB7_OP_CALL, FB7_OP_RETURN,
    FB7_OP_FOREACH, FB7_OP_OK, FB7_OP_FAIL, FB7_OP_PANIC,
    FB7_OP_NATIVE, FB7_OP_FREE, FB7_OP_FOR, FB7_OP_JUMP,
    FB7_OP_CALL_BLOCK, FB7_OP_NEXT, FB7_OP_CALL_FUNCTION,
    FB7_OP_PANIC_RESET, FB7_OP_PANIC_REASON, FB7_OP_FREEZE,
    FB7_OP_PANIC_LOC, FB7_OP_WHILE, FB7_OP_DOWHILE, FB7_OP_LOOP,
    /* CODE v2 value identity and name-binding operations. */
    FB7_OP_VALUE_DEF = 24, FB7_OP_VALUE_USE, FB7_OP_BIND_NAME, FB7_OP_UNBIND_NAME
} FlatFbV7Opcode;

typedef enum {
    FB7_OPERAND_NONE = 0,
    FB7_OPERAND_CONST = 1,       /* value = constant index */
    FB7_OPERAND_BLOCK = 2,       /* value = block ID */
    FB7_OPERAND_FUNCTION = 3,    /* value = function ID */
    FB7_OPERAND_NATIVE = 4,      /* value = native ID */
    FB7_OPERAND_I64 = 5,         /* value = two's-complement bits */
    FB7_OPERAND_U64 = 6,
    FB7_OPERAND_F64 = 7,         /* IEEE-754 binary64 bits */
    FB7_OPERAND_BOOL = 8,        /* value is exactly 0 or 1 */
    FB7_OPERAND_NAME = 9,        /* value = UTF8 constant index */
    FB7_OPERAND_EXPR = 10,       /* value = UTF8 expression constant index */
    FB7_OPERAND_TAG = 11,        /* value = UTF8 tag-expression constant index */
    FB7_OPERAND_VALUE_ID = 12    /* value = immutable program-local VALUE_ID */
} FlatFbV7OperandKind;

typedef enum {
    FB7_CONST_UTF8 = 1,
    FB7_CONST_BYTES = 2,
    FB7_CONST_I64 = 3,
    FB7_CONST_U64 = 4,
    FB7_CONST_F64 = 5,
    FB7_CONST_BOOL = 6
} FlatFbV7ConstantKind;

typedef struct {
    uint32_t block_id;
    uint32_t first_instruction;
    uint32_t instruction_count;
    uint32_t flags;
} FlatFbV7CodeBlock;

typedef struct {
    uint16_t opcode;
    uint16_t flags;
    uint32_t first_operand;
    uint16_t operand_count;
    uint16_t reserved;
    uint32_t source_line;
} FlatFbV7CodeInstruction;

typedef struct {
    uint8_t kind;
    uint8_t flags;
    uint16_t reserved;
    uint64_t value;
    uint32_t aux;
} FlatFbV7CodeOperand;

typedef struct {
    uint8_t kind;
    uint8_t flags;
    uint16_t reserved;
    const uint8_t *data;
    uint32_t length;
} FlatFbV7CodeConstant;

typedef enum {
    FB7_CFG_TERM_FALLTHROUGH = 1, /* exactly one successor */
    FB7_CFG_TERM_JUMP = 2,        /* exactly one successor */
    FB7_CFG_TERM_BRANCH = 3,     /* exactly two successors, in true/false order */
    FB7_CFG_TERM_RETURN = 4,     /* no successors */
    FB7_CFG_TERM_HALT = 5,        /* no successors */
    FB7_CFG_TERM_UNREACHABLE = 6 /* no successors */
} FlatFbV7CfgTerminator;

typedef struct {
    uint32_t first_successor;
    uint16_t successor_count;
    uint8_t terminator;
    uint8_t reserved;
} FlatFbV7CodeBlockCFG;

typedef struct {
    uint32_t block_count;
    uint32_t instruction_count;
    uint32_t operand_count;
    uint32_t constant_count;
    const FlatFbV7CodeBlock *blocks;
    const FlatFbV7CodeInstruction *instructions;
    const FlatFbV7CodeOperand *operands;
    const FlatFbV7CodeConstant *constants;
    /* Present only in CODE v3; one CFG record per block. */
    uint32_t successor_count;
    const FlatFbV7CodeBlockCFG *block_cfg;
    const uint32_t *successors;
} FlatFbV7Code;

typedef struct {
    FlatFbV7Code code;
    FlatFbV7CodeBlock *owned_blocks;
    FlatFbV7CodeInstruction *owned_instructions;
    FlatFbV7CodeOperand *owned_operands;
    FlatFbV7CodeConstant *owned_constants;
    FlatFbV7CodeBlockCFG *owned_block_cfg;
    uint32_t *owned_successors;
} FlatFbV7CodeView;

/* Encode to a newly allocated CODE payload. Caller frees *out_data with free(). */
int flat_fb_v7_encode_code(const FlatFbV7Code *code, uint8_t **out_data, size_t *out_len);
/* Parse a bounded CODE payload. Constant bytes are borrowed from data; arrays are owned. */
int flat_fb_v7_parse_code(const uint8_t *data, size_t len, FlatFbV7CodeView *out);
void flat_fb_v7_free_code(FlatFbV7CodeView *code);

/* CODE v2 preserves the v1 record layout and adds explicit VALUE_ID semantics. */
int flat_fb_v7_encode_code_v2(const FlatFbV7Code *code, uint8_t **out_data, size_t *out_len);
int flat_fb_v7_parse_code_v2(const uint8_t *data, size_t len, FlatFbV7CodeView *out);
/* CODE v3 adds explicit block terminators and ordered CFG successor lists. */
int flat_fb_v7_encode_code_v3(const FlatFbV7Code *code, uint8_t **out_data, size_t *out_len);
int flat_fb_v7_parse_code_v3(const uint8_t *data, size_t len, FlatFbV7CodeView *out);

#endif
