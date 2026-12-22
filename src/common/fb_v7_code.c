#include "fb_v7_code.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t get64(const uint8_t *p) { return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }

static int valid_opcode(uint16_t op, uint16_t version) {
    return op >= FB7_OP_ASSIGN && (op <= FB7_OP_LOOP ||
        (version == FLAT_FB_V7_CODE_VERSION_2 && op >= FB7_OP_VALUE_DEF && op <= FB7_OP_UNBIND_NAME));
}
static int valid_operand(uint8_t k) { return k >= FB7_OPERAND_CONST && k <= FB7_OPERAND_VALUE_ID; }
static int valid_constant(uint8_t k) { return k >= FB7_CONST_UTF8 && k <= FB7_CONST_BOOL; }
static int valid_utf8(const uint8_t *s, uint32_t n) {
    uint32_t i = 0;
    while (i < n) {
        uint32_t c = s[i++];
        if (c < 0x80u) continue;
        if (c >= 0xc2u && c <= 0xdfu) {
            if (i >= n || (s[i++] & 0xc0u) != 0x80u) return 0;
        } else if (c >= 0xe0u && c <= 0xefu) {
            uint32_t a, b;
            if (i + 1u >= n) return 0;
            a = s[i++]; b = s[i++];
            if ((a & 0xc0u) != 0x80u || (b & 0xc0u) != 0x80u) return 0;
            if ((c == 0xe0u && a < 0xa0u) || (c == 0xedu && a >= 0xa0u)) return 0;
        } else if (c >= 0xf0u && c <= 0xf4u) {
            uint32_t a, b, d;
            if (i + 2u >= n) return 0;
            a = s[i++]; b = s[i++]; d = s[i++];
            if ((a & 0xc0u) != 0x80u || (b & 0xc0u) != 0x80u || (d & 0xc0u) != 0x80u) return 0;
            if ((c == 0xf0u && a < 0x90u) || (c == 0xf4u && a >= 0x90u)) return 0;
        } else return 0;
    }
    return 1;
}

static int valid_const_length(uint8_t kind, uint32_t len) {
    switch (kind) {
    case FB7_CONST_I64: case FB7_CONST_U64: case FB7_CONST_F64: return len == 8;
    case FB7_CONST_BOOL: return len == 1;
    case FB7_CONST_UTF8: case FB7_CONST_BYTES: return 1;
    default: return 0;
    }
}

typedef struct {
    const uint8_t *name;
    uint32_t length;
    uint64_t hash;
    uint32_t value_id;
    uint8_t state; /* 0 empty, 1 active, 2 tombstone */
} Fb7BindingSlot;

static uint64_t binding_name_hash(const uint8_t *s, uint32_t n) {
    uint64_t h = UINT64_C(1469598103934665603);
    uint32_t i;
    for (i = 0; i < n; ++i) {
        h ^= s[i];
        h *= UINT64_C(1099511628211);
    }
    return h ? h : 1;
}

static size_t binding_slot_find(Fb7BindingSlot *slots, size_t capacity,
                                const uint8_t *name, uint32_t length,
                                uint64_t hash, int *found) {
    size_t at = (size_t)hash & (capacity - 1u);
    size_t first_tombstone = SIZE_MAX;
    for (;;) {
        Fb7BindingSlot *slot = &slots[at];
        if (slot->state == 0) {
            *found = 0;
            return first_tombstone != SIZE_MAX ? first_tombstone : at;
        }
        if (slot->state == 2) {
            if (first_tombstone == SIZE_MAX) first_tombstone = at;
        } else if (slot->hash == hash && slot->length == length &&
                   memcmp(slot->name, name, length) == 0) {
            *found = 1;
            return at;
        }
        at = (at + 1u) & (capacity - 1u);
    }
}

/* The current CODE v2 contract is a linear instruction stream. CFG-aware
 * binding-state merges are intentionally deferred until explicit successor
 * metadata is part of the schema. */
static int validate_v2_binding_lifecycle(const FlatFbV7Code *c) {
    Fb7BindingSlot *slots;
    size_t capacity = 8u;
    uint32_t i;
    while (capacity < (size_t)c->instruction_count * 2u) {
        if (capacity > SIZE_MAX / 2u) return -1;
        capacity *= 2u;
    }
    if (capacity > SIZE_MAX / sizeof(*slots)) return -1;
    slots = (Fb7BindingSlot *)calloc(capacity, sizeof(*slots));
    if (!slots) return -1;
    for (i = 0; i < c->instruction_count; ++i) {
        const FlatFbV7CodeInstruction *in = &c->instructions[i];
        const FlatFbV7CodeOperand *name_op;
        const FlatFbV7CodeConstant *name_const;
        uint64_t hash;
        size_t at;
        int found = 0;
        if (in->opcode != FB7_OP_BIND_NAME && in->opcode != FB7_OP_UNBIND_NAME) continue;
        name_op = &c->operands[in->first_operand];
        name_const = &c->constants[name_op->value];
        hash = binding_name_hash(name_const->data, name_const->length);
        at = binding_slot_find(slots, capacity, name_const->data,
                               name_const->length, hash, &found);
        if (in->opcode == FB7_OP_BIND_NAME) {
            const FlatFbV7CodeOperand *value_op = &c->operands[in->first_operand + 1u];
            Fb7BindingSlot *slot = &slots[at];
            slot->name = name_const->data;
            slot->length = name_const->length;
            slot->hash = hash;
            slot->value_id = (uint32_t)value_op->value;
            slot->state = 1;
        } else {
            if (!found) {
                free(slots);
                return -1;
            }
            slots[at].state = 2;
            slots[at].name = NULL;
            slots[at].length = 0;
            slots[at].hash = 0;
            slots[at].value_id = 0;
        }
    }
    free(slots);
    return 0;
}

static int validate_cfg_v3(const FlatFbV7Code *c) {
    uint32_t i, next_successor = 0;
    if (!c || !c->block_cfg || (c->successor_count && !c->successors)) return -1;
    for (i = 0; i < c->block_count; ++i) {
        const FlatFbV7CodeBlock *b = &c->blocks[i];
        const FlatFbV7CodeBlockCFG *g = &c->block_cfg[i];
        uint32_t j;
        uint32_t expected;
        if (!b->instruction_count || g->reserved || g->first_successor != next_successor ||
            g->successor_count > c->successor_count - next_successor) return -1;
        switch (g->terminator) {
        case FB7_CFG_TERM_FALLTHROUGH:
        case FB7_CFG_TERM_JUMP: expected = 1; break;
        case FB7_CFG_TERM_BRANCH: expected = 2; break;
        case FB7_CFG_TERM_RETURN:
        case FB7_CFG_TERM_HALT:
        case FB7_CFG_TERM_UNREACHABLE: expected = 0; break;
        default: return -1;
        }
        if (g->successor_count != expected) return -1;
        for (j = 0; j < g->successor_count; ++j) {
            uint32_t target = c->successors[next_successor + j];
            if (target >= c->block_count) return -1;
        }
        next_successor += g->successor_count;
    }
    return next_successor == c->successor_count ? 0 : -1;
}

static int validate_model(const FlatFbV7Code *c, uint16_t version) {
    uint32_t i, next_instr = 0, next_operand = 0, next_value_id = 0;
    uint16_t semantic_version = version == FLAT_FB_V7_CODE_VERSION_3 ? FLAT_FB_V7_CODE_VERSION_2 : version;
    if (!c || !c->blocks || !c->instructions || !c->block_count || !c->instruction_count ||
        c->block_count > UINT16_MAX || c->instruction_count > 1000000u ||
        c->operand_count > 4000000u || c->constant_count > 1000000u ||
        (c->operand_count && !c->operands) || (c->constant_count && !c->constants)) return -1;
    for (i = 0; i < c->block_count; i++) {
        const FlatFbV7CodeBlock *b = &c->blocks[i];
        if (b->flags || b->block_id != i || b->first_instruction != next_instr ||
            b->instruction_count > c->instruction_count - next_instr) return -1;
        next_instr += b->instruction_count;
    }
    if (next_instr != c->instruction_count) return -1;
    for (i = 0; i < c->instruction_count; i++) {
        const FlatFbV7CodeInstruction *in = &c->instructions[i];
        uint32_t j;
        if (!valid_opcode(in->opcode, semantic_version) || in->flags || in->reserved ||
            in->first_operand != next_operand || in->operand_count > c->operand_count - next_operand) return -1;
        for (j = 0; j < in->operand_count; j++) {
            const FlatFbV7CodeOperand *op = &c->operands[next_operand + j];
            if (!valid_operand(op->kind) || op->flags || op->reserved) return -1;
            if (semantic_version == FLAT_FB_V7_CODE_VERSION &&
                (op->kind == FB7_OPERAND_VALUE_ID || in->opcode >= FB7_OP_VALUE_DEF)) return -1;
            if ((op->kind == FB7_OPERAND_CONST || op->kind == FB7_OPERAND_NAME ||
                 op->kind == FB7_OPERAND_EXPR || op->kind == FB7_OPERAND_TAG) &&
                (op->value >= c->constant_count || op->aux != 0)) return -1;
            if (op->kind == FB7_OPERAND_BOOL && (op->value > 1 || op->aux != 0)) return -1;
            if (op->kind == FB7_OPERAND_BLOCK && op->value >= c->block_count) return -1;
            if (op->kind != FB7_OPERAND_CONST && op->kind != FB7_OPERAND_NAME &&
                op->kind != FB7_OPERAND_EXPR && op->kind != FB7_OPERAND_TAG &&
                op->kind != FB7_OPERAND_BOOL && op->aux != 0) return -1;
            if ((op->kind == FB7_OPERAND_NAME || op->kind == FB7_OPERAND_EXPR ||
                 op->kind == FB7_OPERAND_TAG) && c->constants[op->value].kind != FB7_CONST_UTF8) return -1;
        }
        if (semantic_version == FLAT_FB_V7_CODE_VERSION_2) {
            const FlatFbV7CodeOperand *a = in->operand_count ? &c->operands[next_operand] : NULL;
            if (in->opcode == FB7_OP_VALUE_DEF) {
                if (in->operand_count != 1 || a->kind != FB7_OPERAND_VALUE_ID ||
                    a->value != next_value_id || a->value >= UINT32_MAX) return -1;
                next_value_id++;
            } else if (in->opcode == FB7_OP_VALUE_USE) {
                if (in->operand_count != 1 || a->kind != FB7_OPERAND_VALUE_ID ||
                    a->value >= next_value_id) return -1;
            } else if (in->opcode == FB7_OP_BIND_NAME) {
                const FlatFbV7CodeOperand *v;
                if (in->operand_count != 2 || a->kind != FB7_OPERAND_NAME) return -1;
                v = &c->operands[next_operand + 1];
                if (v->kind != FB7_OPERAND_VALUE_ID || v->value >= next_value_id ||
                    c->constants[a->value].length == 0) return -1;
            } else if (in->opcode == FB7_OP_UNBIND_NAME) {
                if (in->operand_count != 1 || a->kind != FB7_OPERAND_NAME ||
                    c->constants[a->value].length == 0) return -1;
            } else {
                uint32_t k;
                for (k = 0; k < in->operand_count; k++) {
                    const FlatFbV7CodeOperand *op = &c->operands[next_operand + k];
                    if (op->kind == FB7_OPERAND_VALUE_ID && op->value >= next_value_id) return -1;
                    if (op->kind == FB7_OPERAND_NAME && c->constants[op->value].length == 0) return -1;
                }
            }
        }
        next_operand += in->operand_count;
    }
    if (next_operand != c->operand_count) return -1;
    for (i = 0; i < c->constant_count; i++) {
        const FlatFbV7CodeConstant *k = &c->constants[i];
        if (!valid_constant(k->kind) || k->flags || k->reserved || !k->data ||
            !valid_const_length(k->kind, k->length)) return -1;
        if (k->kind == FB7_CONST_BOOL && k->data[0] > 1) return -1;
        if (k->kind == FB7_CONST_UTF8 && !valid_utf8(k->data, k->length)) return -1;
    }
    if (semantic_version == FLAT_FB_V7_CODE_VERSION_2 && validate_v2_binding_lifecycle(c) != 0) return -1;
    return 0;
}

static int encode_code_version(const FlatFbV7Code *c, uint16_t version, uint8_t **out_data, size_t *out_len) {
    uint64_t blocks_off, instr_off, operands_off, constants_off, data_off, total;
    uint32_t i;
    uint8_t *p;
    if (!out_data || !out_len) return -1;
    *out_data = NULL; *out_len = 0;
    if (validate_model(c, version) != 0) return -1;
    blocks_off = FLAT_FB_V7_CODE_HEADER_SIZE;
    instr_off = blocks_off + (uint64_t)c->block_count * FLAT_FB_V7_CODE_BLOCK_SIZE;
    operands_off = instr_off + (uint64_t)c->instruction_count * FLAT_FB_V7_CODE_INSTR_SIZE;
    constants_off = operands_off + (uint64_t)c->operand_count * FLAT_FB_V7_CODE_OPERAND_SIZE;
    data_off = constants_off + (uint64_t)c->constant_count * FLAT_FB_V7_CODE_CONST_SIZE;
    total = data_off;
    for (i = 0; i < c->constant_count; i++) {
        if (c->constants[i].length > UINT64_MAX - total) return -1;
        total += c->constants[i].length;
    }
    if (total > SIZE_MAX || total > UINT32_MAX) return -1;
    p = (uint8_t *)calloc(1, (size_t)total);
    if (!p) return -1;
    memcpy(p, FLAT_FB_V7_CODE_MAGIC, 4);
    put16(p + 4, version); put16(p + 6, FLAT_FB_V7_CODE_HEADER_SIZE);
    put32(p + 8, c->block_count); put32(p + 12, c->instruction_count);
    put32(p + 16, c->operand_count); put32(p + 20, c->constant_count);
    put32(p + 24, (uint32_t)blocks_off); put32(p + 28, (uint32_t)instr_off);
    put32(p + 32, (uint32_t)operands_off); put32(p + 36, (uint32_t)constants_off);
    put32(p + 40, (uint32_t)data_off); put32(p + 44, 0);
    for (i = 0; i < c->block_count; i++) {
        uint8_t *r = p + (size_t)blocks_off + (size_t)i * FLAT_FB_V7_CODE_BLOCK_SIZE;
        put32(r, c->blocks[i].block_id); put32(r + 4, c->blocks[i].first_instruction);
        put32(r + 8, c->blocks[i].instruction_count); put32(r + 12, c->blocks[i].flags);
    }
    for (i = 0; i < c->instruction_count; i++) {
        uint8_t *r = p + (size_t)instr_off + (size_t)i * FLAT_FB_V7_CODE_INSTR_SIZE;
        put16(r, c->instructions[i].opcode); put16(r + 2, c->instructions[i].flags);
        put32(r + 4, c->instructions[i].first_operand); put16(r + 8, c->instructions[i].operand_count);
        put16(r + 10, c->instructions[i].reserved); put32(r + 12, c->instructions[i].source_line);
    }
    for (i = 0; i < c->operand_count; i++) {
        uint8_t *r = p + (size_t)operands_off + (size_t)i * FLAT_FB_V7_CODE_OPERAND_SIZE;
        r[0] = c->operands[i].kind; r[1] = c->operands[i].flags; put16(r + 2, c->operands[i].reserved);
        put64(r + 4, c->operands[i].value); put32(r + 12, c->operands[i].aux);
    }
    {
        uint32_t cursor = (uint32_t)data_off;
        for (i = 0; i < c->constant_count; i++) {
            uint8_t *r = p + (size_t)constants_off + (size_t)i * FLAT_FB_V7_CODE_CONST_SIZE;
            r[0] = c->constants[i].kind; r[1] = c->constants[i].flags; put16(r + 2, c->constants[i].reserved);
            put32(r + 4, cursor); put32(r + 8, c->constants[i].length); put32(r + 12, 0);
            memcpy(p + cursor, c->constants[i].data, c->constants[i].length);
            cursor += c->constants[i].length;
        }
    }
    *out_data = p; *out_len = (size_t)total;
    return 0;
}

int flat_fb_v7_encode_code(const FlatFbV7Code *c, uint8_t **out_data, size_t *out_len) {
    return encode_code_version(c, FLAT_FB_V7_CODE_VERSION, out_data, out_len);
}

int flat_fb_v7_encode_code_v2(const FlatFbV7Code *c, uint8_t **out_data, size_t *out_len) {
    return encode_code_version(c, FLAT_FB_V7_CODE_VERSION_2, out_data, out_len);
}

static int parse_code_version(const uint8_t *p, size_t len, uint16_t version, FlatFbV7CodeView *out) {
    uint32_t bc, ic, oc, cc, bo, io, oo, co, data_off, i;
    uint64_t expected, total;
    FlatFbV7CodeView v;
    if (!out) return -1;
    memset(out, 0, sizeof(*out)); memset(&v, 0, sizeof(v));
    if (!p || len < FLAT_FB_V7_CODE_HEADER_SIZE || memcmp(p, FLAT_FB_V7_CODE_MAGIC, 4) != 0 ||
        get16(p + 4) != version || get16(p + 6) != FLAT_FB_V7_CODE_HEADER_SIZE ||
        get32(p + 44) != 0) return -1;
    bc = get32(p + 8); ic = get32(p + 12); oc = get32(p + 16); cc = get32(p + 20);
    bo = get32(p + 24); io = get32(p + 28); oo = get32(p + 32); co = get32(p + 36); data_off = get32(p + 40);
    if (!bc || !ic || bc > UINT16_MAX || ic > 1000000u || oc > 4000000u || cc > 1000000u ||
        bo != FLAT_FB_V7_CODE_HEADER_SIZE) return -1;
    expected = (uint64_t)bo + (uint64_t)bc * FLAT_FB_V7_CODE_BLOCK_SIZE;
    if (expected != io) return -1;
    expected += (uint64_t)ic * FLAT_FB_V7_CODE_INSTR_SIZE;
    if (expected != oo) return -1;
    expected += (uint64_t)oc * FLAT_FB_V7_CODE_OPERAND_SIZE;
    if (expected != co) return -1;
    expected += (uint64_t)cc * FLAT_FB_V7_CODE_CONST_SIZE;
    if (expected != data_off || data_off > len) return -1;
    total = data_off;
    v.owned_blocks = (FlatFbV7CodeBlock *)calloc(bc, sizeof(*v.owned_blocks));
    v.owned_instructions = (FlatFbV7CodeInstruction *)calloc(ic, sizeof(*v.owned_instructions));
    if (oc) v.owned_operands = (FlatFbV7CodeOperand *)calloc(oc, sizeof(*v.owned_operands));
    if (cc) v.owned_constants = (FlatFbV7CodeConstant *)calloc(cc, sizeof(*v.owned_constants));
    if (!v.owned_blocks || !v.owned_instructions || (oc && !v.owned_operands) || (cc && !v.owned_constants)) goto fail;
    for (i = 0; i < bc; i++) {
        const uint8_t *r = p + bo + (size_t)i * FLAT_FB_V7_CODE_BLOCK_SIZE;
        v.owned_blocks[i].block_id = get32(r); v.owned_blocks[i].first_instruction = get32(r + 4);
        v.owned_blocks[i].instruction_count = get32(r + 8); v.owned_blocks[i].flags = get32(r + 12);
    }
    for (i = 0; i < ic; i++) {
        const uint8_t *r = p + io + (size_t)i * FLAT_FB_V7_CODE_INSTR_SIZE;
        v.owned_instructions[i].opcode = get16(r); v.owned_instructions[i].flags = get16(r + 2);
        v.owned_instructions[i].first_operand = get32(r + 4); v.owned_instructions[i].operand_count = get16(r + 8);
        v.owned_instructions[i].reserved = get16(r + 10); v.owned_instructions[i].source_line = get32(r + 12);
    }
    for (i = 0; i < oc; i++) {
        const uint8_t *r = p + oo + (size_t)i * FLAT_FB_V7_CODE_OPERAND_SIZE;
        v.owned_operands[i].kind = r[0]; v.owned_operands[i].flags = r[1]; v.owned_operands[i].reserved = get16(r + 2);
        v.owned_operands[i].value = get64(r + 4); v.owned_operands[i].aux = get32(r + 12);
    }
    {
        uint64_t cursor = data_off;
        for (i = 0; i < cc; i++) {
            const uint8_t *r = p + co + (size_t)i * FLAT_FB_V7_CODE_CONST_SIZE;
            uint32_t off = get32(r + 4), n = get32(r + 8);
            v.owned_constants[i].kind = r[0]; v.owned_constants[i].flags = r[1];
            v.owned_constants[i].reserved = get16(r + 2); v.owned_constants[i].data = NULL;
            v.owned_constants[i].length = n;
            if (get32(r + 12) != 0 || (uint64_t)off != cursor || (uint64_t)off + n > len) goto fail;
            v.owned_constants[i].data = p + off;
            cursor += n;
        }
        total = cursor;
    }
    if (total != len) goto fail;
    v.code.block_count = bc; v.code.instruction_count = ic; v.code.operand_count = oc; v.code.constant_count = cc;
    v.code.blocks = v.owned_blocks; v.code.instructions = v.owned_instructions;
    v.code.operands = v.owned_operands; v.code.constants = v.owned_constants;
    if (validate_model(&v.code, version) != 0) goto fail;
    *out = v;
    return 0;
fail:
    flat_fb_v7_free_code(&v);
    return -1;
}

int flat_fb_v7_parse_code(const uint8_t *p, size_t len, FlatFbV7CodeView *out) {
    return parse_code_version(p, len, FLAT_FB_V7_CODE_VERSION, out);
}

int flat_fb_v7_parse_code_v2(const uint8_t *p, size_t len, FlatFbV7CodeView *out) {
    return parse_code_version(p, len, FLAT_FB_V7_CODE_VERSION_2, out);
}

static uint32_t code_v2_get32(const uint8_t *p) { return get32(p); }

int flat_fb_v7_encode_code_v3(const FlatFbV7Code *c, uint8_t **out_data, size_t *out_len) {
    uint8_t *v2 = NULL, *p = NULL;
    size_t v2_len = 0;
    uint32_t bc, ic, oc, cc, succ, i;
    uint64_t blocks_off, instr_off, operands_off, constants_off, successors_off, data_off, total;
    if (!out_data || !out_len) return -1;
    *out_data = NULL; *out_len = 0;
    if (validate_model(c, FLAT_FB_V7_CODE_VERSION_2) != 0 || validate_cfg_v3(c) != 0) return -1;
    if (encode_code_version(c, FLAT_FB_V7_CODE_VERSION_2, &v2, &v2_len) != 0) return -1;
    bc = c->block_count; ic = c->instruction_count; oc = c->operand_count; cc = c->constant_count; succ = c->successor_count;
    blocks_off = FLAT_FB_V7_CODE_V3_HEADER_SIZE;
    instr_off = blocks_off + (uint64_t)bc * FLAT_FB_V7_CODE_V3_BLOCK_SIZE;
    operands_off = instr_off + (uint64_t)ic * FLAT_FB_V7_CODE_INSTR_SIZE;
    constants_off = operands_off + (uint64_t)oc * FLAT_FB_V7_CODE_OPERAND_SIZE;
    successors_off = constants_off + (uint64_t)cc * FLAT_FB_V7_CODE_CONST_SIZE;
    data_off = successors_off + (uint64_t)succ * 4u;
    total = data_off + (v2_len - (uint64_t)code_v2_get32(v2 + 40));
    if (total > SIZE_MAX || total > UINT32_MAX) { free(v2); return -1; }
    p = (uint8_t *)calloc(1, (size_t)total);
    if (!p) { free(v2); return -1; }
    memcpy(p, FLAT_FB_V7_CODE_MAGIC, 4);
    put16(p + 4, FLAT_FB_V7_CODE_VERSION_3); put16(p + 6, FLAT_FB_V7_CODE_V3_HEADER_SIZE);
    put32(p + 8, bc); put32(p + 12, ic); put32(p + 16, oc); put32(p + 20, cc);
    put32(p + 24, (uint32_t)blocks_off); put32(p + 28, (uint32_t)instr_off);
    put32(p + 32, (uint32_t)operands_off); put32(p + 36, (uint32_t)constants_off);
    put32(p + 40, (uint32_t)data_off); put32(p + 44, succ);
    put32(p + 48, (uint32_t)successors_off); put32(p + 52, 0);
    for (i = 0; i < bc; ++i) {
        uint8_t *r = p + (size_t)blocks_off + (size_t)i * FLAT_FB_V7_CODE_V3_BLOCK_SIZE;
        const FlatFbV7CodeBlockCFG *g = &c->block_cfg[i];
        put32(r, c->blocks[i].block_id); put32(r + 4, c->blocks[i].first_instruction);
        put32(r + 8, c->blocks[i].instruction_count); put32(r + 12, c->blocks[i].flags);
        put32(r + 16, g->first_successor); put16(r + 20, g->successor_count);
        r[22] = g->terminator; r[23] = g->reserved;
    }
    /* The v2 encoder already serialized the remaining tables canonically. */
    memcpy(p + (size_t)instr_off, v2 + get32(v2 + 28), (size_t)ic * FLAT_FB_V7_CODE_INSTR_SIZE);
    memcpy(p + (size_t)operands_off, v2 + get32(v2 + 32), (size_t)oc * FLAT_FB_V7_CODE_OPERAND_SIZE);
    memcpy(p + (size_t)constants_off, v2 + get32(v2 + 36), (size_t)cc * FLAT_FB_V7_CODE_CONST_SIZE);
    for (i = 0; i < cc; ++i) {
        uint8_t *r = p + (size_t)constants_off + (size_t)i * FLAT_FB_V7_CODE_CONST_SIZE;
        uint32_t old_off = get32(r + 4);
        uint32_t n = get32(r + 8);
        put32(r + 4, (uint32_t)(data_off + (old_off - get32(v2 + 40))));
        (void)n;
    }
    for (i = 0; i < succ; ++i) put32(p + (size_t)successors_off + (size_t)i * 4u, c->successors[i]);
    memcpy(p + (size_t)data_off, v2 + get32(v2 + 40), v2_len - get32(v2 + 40));
    free(v2);
    *out_data = p; *out_len = (size_t)total;
    return 0;
}

int flat_fb_v7_parse_code_v3(const uint8_t *p, size_t len, FlatFbV7CodeView *out) {
    uint32_t bc, ic, oc, cc, succ, bo, io, oo, co, data_off, so, i;
    uint64_t expected, cursor;
    FlatFbV7CodeView v;
    if (!out) return -1;
    memset(out, 0, sizeof(*out)); memset(&v, 0, sizeof(v));
    if (!p || len < FLAT_FB_V7_CODE_V3_HEADER_SIZE || memcmp(p, FLAT_FB_V7_CODE_MAGIC, 4) != 0 ||
        get16(p + 4) != FLAT_FB_V7_CODE_VERSION_3 || get16(p + 6) != FLAT_FB_V7_CODE_V3_HEADER_SIZE ||
        get32(p + 52) != 0) return -1;
    bc = get32(p + 8); ic = get32(p + 12); oc = get32(p + 16); cc = get32(p + 20);
    bo = get32(p + 24); io = get32(p + 28); oo = get32(p + 32); co = get32(p + 36);
    data_off = get32(p + 40); succ = get32(p + 44); so = get32(p + 48);
    if (!bc || !ic || bc > UINT16_MAX || ic > 1000000u || oc > 4000000u || cc > 1000000u ||
        succ > 4000000u || bo != FLAT_FB_V7_CODE_V3_HEADER_SIZE) return -1;
    expected = (uint64_t)bo + (uint64_t)bc * FLAT_FB_V7_CODE_V3_BLOCK_SIZE;
    if (expected != io) return -1;
    expected += (uint64_t)ic * FLAT_FB_V7_CODE_INSTR_SIZE; if (expected != oo) return -1;
    expected += (uint64_t)oc * FLAT_FB_V7_CODE_OPERAND_SIZE; if (expected != co) return -1;
    expected += (uint64_t)cc * FLAT_FB_V7_CODE_CONST_SIZE; if (expected != so) return -1;
    expected += (uint64_t)succ * 4u; if (expected != data_off || data_off > len) return -1;
    v.owned_blocks = (FlatFbV7CodeBlock *)calloc(bc, sizeof(*v.owned_blocks));
    v.owned_instructions = (FlatFbV7CodeInstruction *)calloc(ic, sizeof(*v.owned_instructions));
    if (oc) v.owned_operands = (FlatFbV7CodeOperand *)calloc(oc, sizeof(*v.owned_operands));
    if (cc) v.owned_constants = (FlatFbV7CodeConstant *)calloc(cc, sizeof(*v.owned_constants));
    v.owned_block_cfg = (FlatFbV7CodeBlockCFG *)calloc(bc, sizeof(*v.owned_block_cfg));
    if (succ) v.owned_successors = (uint32_t *)calloc(succ, sizeof(*v.owned_successors));
    if (!v.owned_blocks || !v.owned_instructions || (oc && !v.owned_operands) ||
        (cc && !v.owned_constants) || !v.owned_block_cfg || (succ && !v.owned_successors)) goto fail;
    for (i = 0; i < bc; ++i) {
        const uint8_t *r = p + bo + (size_t)i * FLAT_FB_V7_CODE_V3_BLOCK_SIZE;
        FlatFbV7CodeBlockCFG *g = &v.owned_block_cfg[i];
        v.owned_blocks[i].block_id = get32(r); v.owned_blocks[i].first_instruction = get32(r + 4);
        v.owned_blocks[i].instruction_count = get32(r + 8); v.owned_blocks[i].flags = get32(r + 12);
        g->first_successor = get32(r + 16); g->successor_count = get16(r + 20); g->terminator = r[22]; g->reserved = r[23];
    }
    for (i = 0; i < ic; ++i) {
        const uint8_t *r = p + io + (size_t)i * FLAT_FB_V7_CODE_INSTR_SIZE;
        v.owned_instructions[i].opcode = get16(r); v.owned_instructions[i].flags = get16(r + 2);
        v.owned_instructions[i].first_operand = get32(r + 4); v.owned_instructions[i].operand_count = get16(r + 8);
        v.owned_instructions[i].reserved = get16(r + 10); v.owned_instructions[i].source_line = get32(r + 12);
    }
    for (i = 0; i < oc; ++i) {
        const uint8_t *r = p + oo + (size_t)i * FLAT_FB_V7_CODE_OPERAND_SIZE;
        v.owned_operands[i].kind = r[0]; v.owned_operands[i].flags = r[1]; v.owned_operands[i].reserved = get16(r + 2);
        v.owned_operands[i].value = get64(r + 4); v.owned_operands[i].aux = get32(r + 12);
    }
    for (i = 0; i < succ; ++i) v.owned_successors[i] = get32(p + so + (size_t)i * 4u);
    cursor = data_off;
    for (i = 0; i < cc; ++i) {
        const uint8_t *r = p + co + (size_t)i * FLAT_FB_V7_CODE_CONST_SIZE;
        uint32_t off = get32(r + 4), n = get32(r + 8);
        v.owned_constants[i].kind = r[0]; v.owned_constants[i].flags = r[1];
        v.owned_constants[i].reserved = get16(r + 2); v.owned_constants[i].length = n;
        if (get32(r + 12) || (uint64_t)off != cursor || (uint64_t)off + n > len) goto fail;
        v.owned_constants[i].data = p + off; cursor += n;
    }
    if (cursor != len) goto fail;
    v.code.block_count = bc; v.code.instruction_count = ic; v.code.operand_count = oc; v.code.constant_count = cc;
    v.code.blocks = v.owned_blocks; v.code.instructions = v.owned_instructions;
    v.code.operands = v.owned_operands; v.code.constants = v.owned_constants;
    v.code.successor_count = succ; v.code.block_cfg = v.owned_block_cfg; v.code.successors = v.owned_successors;
    if (validate_model(&v.code, FLAT_FB_V7_CODE_VERSION_2) != 0 || validate_cfg_v3(&v.code) != 0) goto fail;
    *out = v; return 0;
fail:
    flat_fb_v7_free_code(&v); return -1;
}

void flat_fb_v7_free_code(FlatFbV7CodeView *v) {
    if (!v) return;
    free(v->owned_blocks); free(v->owned_instructions); free(v->owned_operands); free(v->owned_constants);
    free(v->owned_block_cfg); free(v->owned_successors);
    memset(v, 0, sizeof(*v));
}
