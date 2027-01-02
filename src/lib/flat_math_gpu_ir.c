#include "flat_math_gpu_ir.h"
#include "flat_locale.h"
#include "flat_number.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    FlatMathGpuIr *ir;
    FlatMathGpuIrErr err;
} Parser;

struct FlatMathGpuIr {
    FlatMathGpuIrNode *nodes;
    size_t count;
    size_t capacity;
    int root;
};

static void ws(Parser *p) { while (*p->p && isspace((unsigned char)*p->p)) p->p++; }
static int ident0(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int ident(char c) { return ident0(c) || (c >= '0' && c <= '9'); }

static int add_node(Parser *p, FlatMathGpuIrNode n) {
    FlatMathGpuIr *ir = p->ir;
    if (ir->count == ir->capacity) {
        size_t cap = ir->capacity ? ir->capacity * 2 : 32;
        FlatMathGpuIrNode *v = (FlatMathGpuIrNode *)realloc(ir->nodes, cap * sizeof(*v));
        if (!v) { p->err = FLAT_MATH_GPU_IR_MEMORY; return -1; }
        ir->nodes = v; ir->capacity = cap;
    }
    ir->nodes[ir->count] = n;
    return (int)ir->count++;
}

static int text_node(Parser *p, FlatMathGpuIrOp op, const char *s, size_t n) {
    FlatMathGpuIrNode node;
    char *copy = (char *)malloc(n + 1);
    if (!copy) { p->err = FLAT_MATH_GPU_IR_MEMORY; return -1; }
    memcpy(copy, s, n); copy[n] = '\0';
    memset(&node, 0, sizeof node); node.op = op; node.left = node.right = -1; node.text = copy;
    int id = add_node(p, node);
    if (id < 0) free(copy);
    return id;
}

static int unary(Parser *p);
static int expr(Parser *p);

static int atom(Parser *p) {
    ws(p);
    if (*p->p == '(') {
        p->p++; int n = expr(p); ws(p);
        if (*p->p != ')') { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
        p->p++; return n;
    }
    if (ident0(*p->p)) {
        const char *start = p->p++;
        while (ident(*p->p)) p->p++;
        FlatMathGpuIrOp op = FLAT_MATH_GPU_IR_VARIABLE;
        if (*p->p == '(') {
            size_t name_len = (size_t)(p->p - start);
            int argument, id;
            FlatMathGpuIrNode call;
            FlatMathGpuIrOp agg_op;
            if (name_len == 3 && memcmp(start, "sum", 3) == 0)
                agg_op = FLAT_MATH_GPU_IR_CALL_SUM;
            else if (name_len == 3 && memcmp(start, "min", 3) == 0)
                agg_op = FLAT_MATH_GPU_IR_CALL_MIN;
            else if (name_len == 3 && memcmp(start, "max", 3) == 0)
                agg_op = FLAT_MATH_GPU_IR_CALL_MAX;
            else if (name_len == 3 && memcmp(start, "avg", 3) == 0)
                agg_op = FLAT_MATH_GPU_IR_CALL_AVG;
            else if (name_len == 5 && memcmp(start, "count", 5) == 0)
                agg_op = FLAT_MATH_GPU_IR_CALL_COUNT;
            else {
                if (name_len == 6 && memcmp(start, "filter", 6) == 0) {
                    int cond, value;
                    p->p++;
                    cond = expr(p);
                    if (cond < 0) return -1;
                    ws(p);
                    if (*p->p != ',') { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
                    p->p++;
                    value = expr(p);
                    if (value < 0) return -1;
                    ws(p);
                    if (*p->p != ')') { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
                    p->p++;
                    memset(&call, 0, sizeof call);
                    call.op = FLAT_MATH_GPU_IR_CALL_FILTER;
                    call.left = cond;
                    call.right = value;
                    return add_node(p, call);
                }
                p->err = FLAT_MATH_GPU_IR_SYNTAX;
                return -1;
            }
            p->p++;
            argument = expr(p);
            if (argument < 0) return -1;
            ws(p);
            if (*p->p != ')') { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
            p->p++;
            memset(&call, 0, sizeof call);
            call.op = agg_op;
            call.left = argument;
            call.right = -1;
            call.text = NULL;
            id = add_node(p, call);
            return id;
        }
        if (*p->p == '.' || *p->p == '[') {
            int depth = 0; char quote = 0;
            while (*p->p) {
                char c = *p->p;
                if (quote) { if (c == '\\' && p->p[1]) p->p += 2; else { if (c == quote) quote = 0; p->p++; } continue; }
                if (c == '\'' || c == '"') { quote = c; p->p++; continue; }
                if (c == '[') depth++;
                if (c == ']') { if (depth == 0) break; depth--; }
                if (depth == 0 && (isspace((unsigned char)c) || c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '^' || c == ')' || c == ',')) break;
                p->p++;
            }
            if (depth != 0 || quote) { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
            op = FLAT_MATH_GPU_IR_PATH;
        }
        return text_node(p, op, start, (size_t)(p->p - start));
    }
    char *end = NULL;
    (void)flat_strtod(p->p, &end);
    const char *literal_end;
    size_t literal_len;
    char *literal;
    FlatMathGpuIrNode n;
    char panic[64];
    if (end == p->p) { p->err = FLAT_MATH_GPU_IR_SYNTAX; return -1; }
    literal_end = end;
    /* Numeric suffixes are part of the literal token (for example 7:u64). */
    if (*literal_end == ':') {
        literal_end++;
        while ((*literal_end >= 'a' && *literal_end <= 'z') ||
               (*literal_end >= 'A' && *literal_end <= 'Z') ||
               (*literal_end >= '0' && *literal_end <= '9') || *literal_end == '_')
            literal_end++;
    }
    literal_len = (size_t)(literal_end - p->p);
    literal = (char *)malloc(literal_len + 1);
    if (!literal) { p->err = FLAT_MATH_GPU_IR_MEMORY; return -1; }
    memcpy(literal, p->p, literal_len);
    literal[literal_len] = '\0';
    memset(&n, 0, sizeof n);
    n.op = FLAT_MATH_GPU_IR_NUMBER;
    n.left = n.right = -1;
    if (flat_number_parse_literal_with_optional_suffix(literal, &n.number_value, NULL, NULL,
                                                       panic, sizeof panic) != 0) {
        free(literal);
        p->err = FLAT_MATH_GPU_IR_RANGE;
        return -1;
    }
    free(literal);
    n.type_kind = flat_number_stor_to_slot_kind(flat_number_stor(&n.number_value));
    n.type_known = n.type_kind != FLAT_SLOT_TYPE_NONE;
    n.type_explicit = literal_end != end;
    n.number = flat_number_as_f64(&n.number_value);
    if (!isfinite(n.number)) { p->err = FLAT_MATH_GPU_IR_RANGE; return -1; }
    p->p = literal_end;
    return add_node(p, n);
}

static int make_op(Parser *p, FlatMathGpuIrOp op, int a, int b) {
    FlatMathGpuIrNode n; memset(&n, 0, sizeof n); n.op = op; n.left = a; n.right = b; return add_node(p, n);
}

/* Power is right-associative and binds more tightly than unary +/- . */
static int power(Parser *p) {
    int a = atom(p); if (a < 0) return -1; ws(p);
    if (*p->p == '^') { p->p++; int b = unary(p); if (b < 0) return -1; return make_op(p, FLAT_MATH_GPU_IR_POW, a, b); }
    return a;
}
static int unary(Parser *p) {
    ws(p);
    if (*p->p == '+' || *p->p == '-') { char c = *p->p++; int a = power(p); if (a < 0) return -1; return make_op(p, c == '+' ? FLAT_MATH_GPU_IR_POS : FLAT_MATH_GPU_IR_NEG, a, -1); }
    return power(p);
}
static int mul(Parser *p) {
    int a = unary(p); if (a < 0) return -1;
    for (;;) { ws(p); FlatMathGpuIrOp op;
        if (p->p[0] == '%' && p->p[1] == '%') { op = FLAT_MATH_GPU_IR_FLOOR_MOD; p->p += 2; }
        else if (*p->p == '%') { op = FLAT_MATH_GPU_IR_MOD; p->p++; }
        else if (*p->p == '*') { op = FLAT_MATH_GPU_IR_MUL; p->p++; }
        else if (*p->p == '/') { op = FLAT_MATH_GPU_IR_DIV; p->p++; }
        else break;
        int b = unary(p); if (b < 0) return -1; a = make_op(p, op, a, b); if (a < 0) return -1;
    } return a;
}
static int additive(Parser *p) {
    int a = mul(p); if (a < 0) return -1;
    for (;;) { ws(p); FlatMathGpuIrOp op;
        if (*p->p == '+') { op = FLAT_MATH_GPU_IR_ADD; p->p++; }
        else if (*p->p == '-') { op = FLAT_MATH_GPU_IR_SUB; p->p++; }
        else break;
        int b = mul(p); if (b < 0) return -1; a = make_op(p, op, a, b); if (a < 0) return -1;
    } return a;
}
static int expr(Parser *p) {
    int a = additive(p);
    if (a < 0) return -1;
    for (;;) {
        ws(p);
        FlatMathGpuIrOp op;
        size_t n = 0;
        if (p->p[0] == '<' && p->p[1] == '=') { op = FLAT_MATH_GPU_IR_LE; n = 2; }
        else if (p->p[0] == '>' && p->p[1] == '=') { op = FLAT_MATH_GPU_IR_GE; n = 2; }
        else if (p->p[0] == '=' && p->p[1] == '=') { op = FLAT_MATH_GPU_IR_EQ; n = 2; }
        else if (p->p[0] == '!' && p->p[1] == '=') { op = FLAT_MATH_GPU_IR_NE; n = 2; }
        else if (*p->p == '<') { op = FLAT_MATH_GPU_IR_LT; n = 1; }
        else if (*p->p == '>') { op = FLAT_MATH_GPU_IR_GT; n = 1; }
        else break;
        p->p += n;
        { int b = additive(p); if (b < 0) return -1; a = make_op(p, op, a, b); if (a < 0) return -1; }
    }
    return a;
}

FlatMathGpuIrErr flat_math_gpu_ir_parse(const char *source, FlatMathGpuIr **out) {
    if (out) *out = NULL;
    if (!source || !out) return FLAT_MATH_GPU_IR_SYNTAX;
    FlatMathGpuIr *ir = (FlatMathGpuIr *)calloc(1, sizeof(*ir));
    if (!ir) return FLAT_MATH_GPU_IR_MEMORY;
    Parser p = { source, ir, FLAT_MATH_GPU_IR_OK };
    int root = expr(&p); ws(&p);
    if (p.err == FLAT_MATH_GPU_IR_OK && (*p.p != '\0' || root < 0)) p.err = FLAT_MATH_GPU_IR_SYNTAX;
    if (p.err == FLAT_MATH_GPU_IR_OK) ir->root = root;
    if (p.err != FLAT_MATH_GPU_IR_OK) { flat_math_gpu_ir_destroy(ir); return p.err; }
    *out = ir; return FLAT_MATH_GPU_IR_OK;
}
void flat_math_gpu_ir_destroy(FlatMathGpuIr *ir) {
    if (!ir) return;
    for (size_t i = 0; i < ir->count; i++) free((void *)ir->nodes[i].text);
    free(ir->nodes); free(ir);
}
size_t flat_math_gpu_ir_node_count(const FlatMathGpuIr *ir) { return ir ? ir->count : 0; }
int flat_math_gpu_ir_root(const FlatMathGpuIr *ir) { return ir ? ir->root : -1; }
const FlatMathGpuIrNode *flat_math_gpu_ir_node(const FlatMathGpuIr *ir, size_t i) { return ir && i < ir->count ? &ir->nodes[i] : NULL; }

int flat_math_gpu_ir_set_node_type(FlatMathGpuIr *ir, size_t index, FlatSlotTypeKind kind) {
    if (!ir || index >= ir->count || kind == FLAT_SLOT_TYPE_NONE ||
        kind == FLAT_SLOT_TYPE_DYNAMIC) return -1;
    ir->nodes[index].type_kind = kind;
    ir->nodes[index].type_known = 1;
    return 0;
}

int flat_math_gpu_ir_coerce_unsuffixed_integer(FlatMathGpuIr *ir, size_t index,
                                               FlatSlotTypeKind kind) {
    FlatMathGpuIrNode *node;
    FlatValue converted;
    char panic[64];
    if (!ir || index >= ir->count || kind == FLAT_SLOT_TYPE_NONE) return -1;
    node = &ir->nodes[index];
    if (node->op != FLAT_MATH_GPU_IR_NUMBER || node->type_explicit ||
        node->type_kind != FLAT_SLOT_TYPE_F64)
        return -1;
    if (kind == FLAT_SLOT_TYPE_F32) {
        double value = flat_number_as_f64(&node->number_value);
        float narrowed = (float)value;
        if (!isfinite(value) || !isfinite(narrowed) || (double)narrowed != value)
            return -1;
        flat_number_set_decimal_f32(&converted, narrowed);
    } else {
        if (kind != FLAT_SLOT_TYPE_S8 && kind != FLAT_SLOT_TYPE_S16 &&
            kind != FLAT_SLOT_TYPE_S32 && kind != FLAT_SLOT_TYPE_U8 &&
            kind != FLAT_SLOT_TYPE_U16 && kind != FLAT_SLOT_TYPE_U32)
            return -1;
        if (flat_number_coerce_for_slot(&node->number_value, kind, &converted,
                                        panic, sizeof panic) != 0) return -1;
    }
    node->number_value = converted;
    node->number = flat_number_as_f64(&converted);
    node->type_kind = kind;
    node->type_known = 1;
    return 0;
}
