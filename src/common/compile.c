#include "fgir.h"
#include "flat_func.h"
#include "flat_func_tag.h"
#include "flat.h"
#include "flat_value.h"
#include "fb_format.h"
#include "fb_v7_code.h"
#include "fb_version.h"
#include "flat_guard.h"
#include "flat_line_label.h"
#include "flat_native.h"
#include "flat_native_tag.h"
#include "flat_native_use.h"
#include "flat_native_util.h"
#include "flat_lit.h"
#include "flat_number.h"
#include "flat_slot_type.h"
#include "flat_schema.h"
#include "flat_fb_dense.h"
#include "flat_runtime_limits.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef char VarName[64];


/* --- var_slots: distinct bind target names across the whole linked program --- */

typedef struct {
    char (*names)[FLAT_VAR_NAME_MAX + 1];
    int *table; /* open addressing; value = index into names or -1 */
    size_t table_size;
    int count;
} VarSet;

static uint32_t varset_hash(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

/* returns 0 ok (added or present), 1 if cap exceeded, -1 on OOM */
static int varset_add(VarSet *vs, const char *raw) {
    char name[FLAT_VAR_NAME_MAX + 1];
    size_t pos;

    snprintf(name, sizeof name, "%s", raw);
    if (name[0] == '\0') {
        return 0;
    }
    pos = varset_hash(name) & (vs->table_size - 1);
    while (vs->table[pos] >= 0) {
        if (strcmp(vs->names[vs->table[pos]], name) == 0) {
            return 0;
        }
        pos = (pos + 1) & (vs->table_size - 1);
    }
    if (vs->count >= FLAT_MAX_VARS) {
        return 1;
    }
    memcpy(vs->names[vs->count], name, sizeof name);
    vs->table[pos] = vs->count++;
    return 0;
}

static int varset_add_block_params(VarSet *vs, const FgirBlock *block, char *err,
                                   size_t err_size) {
    int i;
    if (!vs || !block || block->param_count < 0 || block->param_count > FGIR_MAX_PARAMS) {
        snprintf(err, err_size, "invalid block parameter count");
        return -1;
    }
    for (i = 0; i < block->param_count; i++) {
        const char *name = block->params[i];
        char parsed_name[FLAT_VAR_NAME_MAX + 1];
        FlatSlotType parsed_type;
        int has_type = 0;
        int j;
        if (!name[0] || strlen(name) > FLAT_VAR_NAME_MAX ||
            strcmp(name, "null") == 0 || strcmp(name, "true") == 0 ||
            strcmp(name, "false") == 0 ||
            flat_bind_parse_lhs(name, parsed_name, sizeof parsed_name, &parsed_type,
                                &has_type) != 0 || has_type || strcmp(parsed_name, name) != 0) {
            snprintf(err, err_size, "invalid or typed block parameter name in %s", block->label);
            return -1;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(block->params[j], name) == 0) {
                snprintf(err, err_size, "duplicate block parameter %s in %s", name,
                         block->label);
                return -1;
            }
        }
        if (varset_add(vs, name) != 0) {
            snprintf(err, err_size, "too many distinct variables or invalid block parameters");
            return -1;
        }
    }
    return 0;
}

static int bind_name_forbidden(const char *n) {
    return strcmp(n, "null") == 0 || strcmp(n, "true") == 0 || strcmp(n, "false") == 0;
}

static int varset_add_assign_lhs(VarSet *vs, const char *text,
                                 const FlatSchemaCatalog *schemas) {
    char buf[FGIR_MAX_LINE];
    char *bind;
    char *value;
    FlatAssignSplitForm form;

    (void)value;
    snprintf(buf, sizeof buf, "%s", text);
    (void)flat_assign_strip_const_prefix(buf, NULL);
    if (flat_assign_split_line(buf, &bind, &value, &form) != 0) {
        return 0;
    }
    if (bind[0] == '\0' || bind_name_forbidden(bind)) {
        return 0;
    }
    {
        char name[FLAT_VAR_NAME_MAX + 1];
        FlatSlotType ty;
        int has;

        if (schemas) {
            if (flat_bind_parse_lhs_catalog(bind, name, sizeof name, &ty, &has,
                                            schemas) != 0 ||
                name[0] == '\0') {
                return 0;
            }
        } else if (flat_bind_parse_lhs(bind, name, sizeof name, &ty, &has) != 0 ||
                   name[0] == '\0') {
            return 0;
        }
        return varset_add(vs, name);
    }
}

static int varset_has_name(const VarSet *vs, const char *name) {
    size_t pos;
    char key[FLAT_VAR_NAME_MAX + 1];

    if (!vs || !name || !name[0]) {
        return 0;
    }
    snprintf(key, sizeof key, "%s", name);
    pos = varset_hash(key) & (vs->table_size - 1);
    while (vs->table[pos] >= 0) {
        if (strcmp(vs->names[vs->table[pos]], key) == 0) {
            return 1;
        }
        pos = (pos + 1) & (vs->table_size - 1);
    }
    return 0;
}

static int varset_add_dense_bindings(VarSet *vs, const FgirProgram *prog,
                                     const FgirBlock *block, const FgirInstr *ins) {
    char names[FGIR_MAX_FUNC_RETURNS][64];
    int count = 0;
    int rc = flat_fb_dense_lower_bindings(prog, block, ins, names, &count);
    int i;
    if (rc < 0) return -1;
    if (rc == 0) return 0;
    for (i = 0; i < count; i++) {
        if (!bind_name_forbidden(names[i])) {
            rc = varset_add(vs, names[i]);
            if (rc != 0) return rc;
        }
    }
    return 0;
}

static int validate_free_in_program(const FgirProgram *prog,
                                    const FlatSchemaCatalog *schemas, char *err,
                                    size_t err_size) {
    VarSet vs;
    int bi, ii;
    int rc = 0;

    memset(&vs, 0, sizeof vs);
    vs.table_size = 65536;
    vs.names = malloc((size_t)FLAT_MAX_VARS * sizeof *vs.names);
    vs.table = malloc(vs.table_size * sizeof *vs.table);
    if (!vs.names || !vs.table) {
        free(vs.names);
        free(vs.table);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    memset(vs.table, 0xff, vs.table_size * sizeof *vs.table);

    for (bi = 0; bi < prog->block_count && rc == 0; bi++) {
        const FgirBlock *b = &prog->blocks[bi];
        if (varset_add_block_params(&vs, b, err, err_size) != 0) rc = -1;
        for (ii = 0; ii < b->instr_count && rc == 0; ii++) {
            const FgirInstr *ins = &b->instr[ii];
            char dense_text[FGIR_MAX_LINE];
            const char *ins_text = ins->text;
            int dense_rc = flat_fb_dense_lower_text(prog, b, ins, dense_text, sizeof dense_text);
            if (dense_rc < 0) {
                snprintf(err, err_size, "invalid structured dense operands in %s instruction %d",
                         b->label, ins->index);
                rc = -1;
                break;
            }
            if (dense_rc > 0) ins_text = dense_text;
            rc = varset_add_dense_bindings(&vs, prog, b, ins);
            if (rc != 0) break;
            switch (ins->kind) {
            case FGIR_ASSIGN:
                rc = varset_add_assign_lhs(&vs, ins_text, schemas);
                break;
            case FGIR_IO:
            case FGIR_CALL:
            case FGIR_CALL_BLOCK:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->call_out[0] &&
                    !bind_name_forbidden(ins->call_out)) {
                    rc = varset_add(&vs, ins->call_out);
                }
                break;
            case FGIR_FOREACH:
            case FGIR_FOR:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->foreach_item[0] &&
                    !bind_name_forbidden(ins->foreach_item)) {
                    rc = varset_add(&vs, ins->foreach_item);
                }
                break;
            case FGIR_WHILE:
            case FGIR_DOWHILE:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->loop_cond_is_var &&
                    ins->loop_cond[0] && !bind_name_forbidden(ins->loop_cond)) {
                    rc = varset_add(&vs, ins->loop_cond);
                }
                break;
            case FGIR_PANIC_REASON: {
                char var[64];
                if (flat_parse_panic_reason_bind(ins_text, var, sizeof var) == 0) {
                    rc = varset_add(&vs, var);
                }
                break;
            }
            case FGIR_PANIC_LOC: {
                char var[64];
                if (flat_parse_panic_loc_bind(ins_text, var, sizeof var) == 0) {
                    rc = varset_add(&vs, var);
                }
                break;
            }
            default:
                break;
            }
        }
    }
    if (rc == 1) {
        snprintf(err, err_size, "too many distinct variables for free validation");
        rc = -1;
    }

    for (bi = 0; bi < prog->block_count && rc == 0; bi++) {
        const FgirBlock *b = &prog->blocks[bi];
        for (ii = 0; ii < b->instr_count && rc == 0; ii++) {
            const FgirInstr *ins = &b->instr[ii];
            if (ins->kind == FGIR_FREE) {
                char var[64];
                if (flat_parse_free_varname(ins->text, var, sizeof var) != 0) {
                    snprintf(err, err_size, "invalid free: %s", ins->text);
                    rc = -1;
                    break;
                }
                if (!varset_has_name(&vs, var)) {
                    snprintf(err, err_size, "free of undeclared variable %s in %s", var,
                             b->label);
                    rc = -1;
                }
            }
            if (ins->kind == FGIR_FREEZE) {
                char var[64];
                if (flat_parse_freeze_varname(ins->text, var, sizeof var) != 0) {
                    snprintf(err, err_size, "invalid freeze: %s", ins->text);
                    rc = -1;
                    break;
                }
                if (!varset_has_name(&vs, var)) {
                    snprintf(err, err_size, "freeze of undeclared variable %s in %s", var,
                             b->label);
                    rc = -1;
                }
            }
        }
    }

    free(vs.names);
    free(vs.table);
    return rc;
}

/* Scans every instruction that can create a variable at runtime:
 *   FGIR_ASSIGN lhs, FGIR_IO bind (-> var), FGIR_CALL out, FGIR_FOREACH item. */
static int count_var_slots(const FgirProgram *prog, const FlatSchemaCatalog *schemas,
                           uint32_t *out_slots, char *err, size_t err_size) {
    VarSet vs;
    int bi, ii;
    int rc = 0;

    memset(&vs, 0, sizeof vs);
    vs.table_size = 65536; /* power of two, > 2 * FLAT_MAX_VARS */
    vs.names = malloc((size_t)FLAT_MAX_VARS * sizeof *vs.names);
    vs.table = malloc(vs.table_size * sizeof *vs.table);
    if (!vs.names || !vs.table) {
        free(vs.names);
        free(vs.table);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    memset(vs.table, 0xff, vs.table_size * sizeof *vs.table);

    for (bi = 0; bi < prog->block_count && rc == 0; bi++) {
        const FgirBlock *b = &prog->blocks[bi];
        if (varset_add_block_params(&vs, b, err, err_size) != 0) rc = -1;
        for (ii = 0; ii < b->instr_count && rc == 0; ii++) {
            const FgirInstr *ins = &b->instr[ii];
            char dense_text[FGIR_MAX_LINE];
            const char *ins_text = ins->text;
            int dense_rc = flat_fb_dense_lower_text(prog, b, ins, dense_text, sizeof dense_text);
            if (dense_rc < 0) {
                snprintf(err, err_size, "invalid structured dense operands in %s instruction %d",
                         b->label, ins->index);
                rc = -1;
                break;
            }
            if (dense_rc > 0) ins_text = dense_text;
            rc = varset_add_dense_bindings(&vs, prog, b, ins);
            if (rc != 0) break;
            switch (ins->kind) {
            case FGIR_ASSIGN:
                rc = varset_add_assign_lhs(&vs, ins_text, schemas);
                break;
            case FGIR_IO:
            case FGIR_CALL:
            case FGIR_CALL_BLOCK:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->call_out[0] &&
                    !bind_name_forbidden(ins->call_out)) {
                    rc = varset_add(&vs, ins->call_out);
                }
                break;
            case FGIR_FOREACH:
            case FGIR_FOR:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->foreach_item[0] &&
                    !bind_name_forbidden(ins->foreach_item)) {
                    rc = varset_add(&vs, ins->foreach_item);
                }
                break;
            case FGIR_WHILE:
            case FGIR_DOWHILE:
                if (ins->dense_op == FGIR_DENSE_OP_NONE && ins->loop_cond_is_var &&
                    ins->loop_cond[0] && !bind_name_forbidden(ins->loop_cond)) {
                    rc = varset_add(&vs, ins->loop_cond);
                }
                break;
            case FGIR_PANIC_REASON: {
                char var[64];
                if (flat_parse_panic_reason_bind(ins_text, var, sizeof var) == 0) {
                    rc = varset_add(&vs, var);
                }
                break;
            }
            case FGIR_PANIC_LOC: {
                char var[64];
                if (flat_parse_panic_loc_bind(ins_text, var, sizeof var) == 0) {
                    rc = varset_add(&vs, var);
                }
                break;
            }
            default:
                break;
            }
        }
    }
    if (rc == 1) {
        snprintf(err, err_size,
                 "too many distinct variables: program binds more than %d names (FLAT_MAX_VARS)",
                 FLAT_MAX_VARS);
        rc = -1;
    } else if (rc == 0) {
        *out_slots = (uint32_t)vs.count;
    }
    free(vs.names);
    free(vs.table);
    return rc == 0 ? 0 : -1;
}

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
} EmitBuf;

static int emit_u8(EmitBuf *e, uint8_t v) {
    if (e->len + 1 > e->cap) {
        size_t n = e->cap ? e->cap * 2 : 256;
        uint8_t *p = realloc(e->buf, n);
        if (!p) {
            return -1;
        }
        e->buf = p;
        e->cap = n;
    }
    e->buf[e->len++] = v;
    return 0;
}

static int emit_bytes(EmitBuf *e, const void *p, size_t n) {
    const uint8_t *b = p;
    size_t i;
    for (i = 0; i < n; i++) {
        if (emit_u8(e, b[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

static int emit_instr(EmitBuf *e, uint8_t op, const void *payload, uint8_t plen) {
    if (emit_u8(e, op) != 0 || emit_u8(e, plen) != 0) {
        return -1;
    }
    if (plen > 0 && payload && emit_bytes(e, payload, plen) != 0) {
        return -1;
    }
    return 0;
}

typedef struct {
    FlatPanicSite *items;
    size_t count;
    size_t cap;
} CompilePanicSites;

typedef struct {
    const FlatSchemaCatalog *schemas;
    CompilePanicSites panic_sites;
    CompilePanicSites *emit_panic_sites;
    uint32_t emit_insn_ip;
    char emit_panic_loc[FLAT_PANIC_LOC_MAX];
} FlatCompileContext;

static int panic_site_push(CompilePanicSites *ps, uint32_t ip, const char *loc) {
    FlatPanicSite *p;

    if (!ps || !loc || loc[0] == '\0') {
        return 0;
    }
    if (ps->count > 0 && ps->items[ps->count - 1].ip == ip &&
        strcmp(ps->items[ps->count - 1].loc, loc) == 0) {
        return 0;
    }
    if (ps->count + 1 > ps->cap) {
        size_t ncap = ps->cap ? ps->cap * 2 : 256;
        p = realloc(ps->items, ncap * sizeof(FlatPanicSite));
        if (!p) {
            return -1;
        }
        ps->items = p;
        ps->cap = ncap;
    }
    ps->items[ps->count].ip = ip;
    snprintf(ps->items[ps->count].loc, sizeof ps->items[ps->count].loc, "%s", loc);
    ps->count++;
    return 0;
}

static const FgirInstr *fgir_panic_site_instr(const FgirBlock *b, const FgirInstr *ins) {
    if (b && ins && ins->sugar_panic_share_index > 0 &&
        ins->sugar_panic_share_index <= b->instr_count) {
        return &b->instr[ins->sugar_panic_share_index - 1];
    }
    return ins;
}

static void flat_panic_loc_fmt(const FgirBlock *b, const FgirInstr *ins, char *out, size_t out_sz) {
    if (!b || !ins || !out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    ins = fgir_panic_site_instr(b, ins);
    if (ins->line_label[0]) {
        snprintf(out, out_sz, "%s.%s", b->label, ins->line_label);
    } else if (ins->index > 0) {
        snprintf(out, out_sz, "%s.%d", b->label, ins->index);
    }
}

static int emit_instr_site(FlatCompileContext *ctx, EmitBuf *e, uint8_t op,
                           const void *payload, uint8_t plen) {
    if (emit_instr(e, op, payload, plen) != 0) {
        return -1;
    }
    if (ctx && ctx->emit_panic_sites && ctx->emit_panic_loc[0]) {
        return panic_site_push(ctx->emit_panic_sites, ctx->emit_insn_ip,
                               ctx->emit_panic_loc);
    }
    return 0;
}

static uint32_t hash_label_u32(const char *label) {
    uint32_t h = 5381u;
    const unsigned char *p;
    for (p = (const unsigned char *)label; *p; p++) {
        h = h * 33u + *p;
    }
    return h;
}

static int block_id_for(const FgirBlock *b) {
    if (strcmp(b->label, "#main") == 0) {
        return FLAT_FB_BLOCK_ID_MAIN;
    }
    return (int)hash_label_u32(b->label);
}

static int find_block_idx(const FgirProgram *p, const char *label) {
    int i;
    for (i = 0; i < p->block_count; i++) {
        if (strcmp(p->blocks[i].label, label) == 0) {
            return i;
        }
    }
    return -1;
}

/* Room for "#or." / "#panic." + block label + suffix (GCC -Wformat-truncation). */
enum { FLAT_HANDLER_LABEL_BUF = 12 + FGIR_MAX_LABEL + 64 };

static int find_guard_handler(const FgirProgram *prog, const FgirBlock *b, const FgirInstr *ins) {
    char lab[FLAT_HANDLER_LABEL_BUF];
    int idx;

    snprintf(lab, sizeof lab, FLAT_OR_HANDLER_PREFIX "%s.%d", b->label, ins->index);
    idx = find_block_idx(prog, lab);
    if (idx >= 0) {
        return idx;
    }
    if (ins->line_label[0]) {
        snprintf(lab, sizeof lab, FLAT_OR_HANDLER_PREFIX "%s.%s", b->label, ins->line_label);
        idx = find_block_idx(prog, lab);
        if (idx >= 0) {
            return idx;
        }
        if (flat_label_is_or_handler(b->label)) {
            snprintf(lab, sizeof lab, FLAT_OR_HANDLER_PREFIX "%s", ins->line_label);
            return find_block_idx(prog, lab);
        }
    }
    return -1;
}

static int find_panic_handler(const FgirProgram *prog, const FgirBlock *b, const FgirInstr *ins) {
    char lab[FLAT_HANDLER_LABEL_BUF];
    int idx;

    ins = fgir_panic_site_instr(b, ins);
    snprintf(lab, sizeof lab, "#panic.%s.%d", b->label, ins->index);
    idx = find_block_idx(prog, lab);
    if (idx >= 0) {
        return idx;
    }
    if (ins->line_label[0]) {
        snprintf(lab, sizeof lab, "#panic.%s.%s", b->label, ins->line_label);
        idx = find_block_idx(prog, lab);
        if (idx >= 0) return idx;
        if (strncmp(b->label, "#panic.", 7) == 0) {
            snprintf(lab, sizeof lab, "#panic.%s", ins->line_label);
            return find_block_idx(prog, lab);
        }
    }
    snprintf(lab, sizeof lab, "#panic.%s.any", b->label);
    idx = find_block_idx(prog, lab);
    if (idx >= 0) return idx;
    return -1;
}

static int validate_line_label_handlers(const FgirProgram *prog, char *err, size_t err_size) {
    int i;

    for (i = 0; i < prog->block_count; i++) {
        const char *lab = prog->blocks[i].label;
        char canonical[FGIR_MAX_LABEL];

        if (!flat_label_is_or_handler(lab) && strncmp(lab, "#panic.", 7) != 0) {
            continue;
        }
        if (flat_line_label_resolve_handler(prog, lab, canonical, sizeof canonical, err,
                                            err_size) < 0) {
            return -1;
        }
    }
    return 0;
}

static int validate_panic_handlers_no_return(const FgirProgram *prog, char *err, size_t err_size) {
    int bi, ii;

    for (bi = 0; bi < prog->block_count; bi++) {
        const char *lab = prog->blocks[bi].label;

        if (strncmp(lab, "#panic.", 7) != 0 && strcmp(lab, "#panic.any") != 0) {
            continue;
        }
        for (ii = 0; ii < prog->blocks[bi].instr_count; ii++) {
            if (prog->blocks[bi].instr[ii].kind == FGIR_RETURN) {
                snprintf(err, err_size,
                         "return is not allowed in panic handler block \"%s\" (use OK, FAIL, or "
                         "jump)",
                         lab);
                return -1;
            }
        }
    }
    return 0;
}

typedef struct {
    size_t abs_offset;
} BlockOff;

static int loop_block_compile_idx(const FgirProgram *prog, const char *tok) {
    char label[FGIR_MAX_LABEL];

    if (!tok || !tok[0]) {
        return -1;
    }
    if (tok[0] == '#') {
        return find_block_idx(prog, tok);
    }
    snprintf(label, sizeof label, "#%s", tok);
    return find_block_idx(prog, label);
}

static int fgir_block_ends_control(const FgirBlock *b) {
    FgirInstrKind kind;
    if (!b || !b->instr || b->instr_count <= 0) return 0;
    kind = b->instr[b->instr_count - 1].kind;
    return kind == FGIR_OK || kind == FGIR_FAIL || kind == FGIR_RETURN ||
           kind == FGIR_NEXT || kind == FGIR_JUMP;
}

static int emit_block_code(FlatCompileContext *ctx, EmitBuf *code, const FgirProgram *prog,
                           int bi, const BlockOff *offs, size_t stream_base,
                           CompilePanicSites *panic_sites, char *err, size_t err_size) {
    const FgirBlock *b = &prog->blocks[bi];
    int j;

    if (ctx) ctx->emit_panic_sites = panic_sites;
    for (j = 0; j < b->instr_count; j++) {
        const FgirInstr *ins = &b->instr[j];
        char dense_text[FGIR_MAX_LINE];
        const char *instr_text = ins->text;
        int dense_text_rc = flat_fb_dense_lower_text(prog, b, ins, dense_text,
                                                     sizeof dense_text);
        if (dense_text_rc < 0) {
            snprintf(err, err_size, "invalid structured dense operands in %s instruction %d",
                     b->label, ins->index);
            return -1;
        }
        if (dense_text_rc > 0) instr_text = dense_text;
        if (ctx) {
            ctx->emit_insn_ip = (uint32_t)(stream_base + code->len);
            flat_panic_loc_fmt(b, ins, ctx->emit_panic_loc, sizeof ctx->emit_panic_loc);
        }
        switch (ins->kind) {
        case FGIR_OK:
            if (emit_instr_site(ctx, code, OP_OK, NULL, 0) != 0) {
                return -1;
            }
            break;
        case FGIR_FAIL:
            if (emit_instr_site(ctx, code, OP_FAIL, NULL, 0) != 0) {
                return -1;
            }
            break;
        case FGIR_RETURN:
            if (emit_instr_site(ctx, code, OP_RETURN, NULL, 0) != 0) {
                return -1;
            }
            break;
        case FGIR_NEXT:
            if (emit_instr_site(ctx, code, OP_NEXT, NULL, 0) != 0) {
                return -1;
            }
            break;
        case FGIR_ASSIGN: {
            uint8_t payload[1 + FGIR_MAX_LINE + 4];
            uint32_t or_off = 0;
            size_t tlen = strlen(instr_text) + 1;
            uint8_t plen;
            char assign_chk[FGIR_MAX_LINE];
            char *bind;
            char *value;
            FlatAssignSplitForm form;

            snprintf(assign_chk, sizeof assign_chk, "%s", instr_text);
            {
                int is_const = 0;

                if (flat_assign_strip_const_prefix(assign_chk, &is_const) != 0) {
                    snprintf(err, err_size, "invalid assignment: %s", instr_text);
                    return -1;
                }
                if (is_const && !flat_assign_lhs_has_type_in_bind(assign_chk)) {
                    snprintf(err, err_size, "const bind requires :type: %s", instr_text);
                    return -1;
                }
            }
            if (flat_assign_split_line(assign_chk, &bind, &value, &form) != 0) {
                snprintf(err, err_size, "invalid assignment: %s", instr_text);
                return -1;
            }
            if (flat_bind_validate_lhs(bind, ctx ? ctx->schemas : NULL, err, err_size) != 0) {
                return -1;
            }
            {
                const char *rv = value;
                while (*rv == ' ' || *rv == '\t') {
                    rv++;
                }
                if (*rv == '^') {
                    char lit_why[64];
                    if (flat_lit_validate_blob_rhs(value, lit_why, sizeof lit_why) != 0) {
                        snprintf(err, err_size, "%s: %s",
                                 lit_why[0] ? lit_why : "lit.hex", instr_text);
                        return -1;
                    }
                }
            }
            if (tlen + 1 > sizeof payload) {
                snprintf(err, err_size, "assign too long");
                return -1;
            }
            if (ins->line_mod == FGIR_LINE_MOD_TILDE) {
                int bt_idx = find_guard_handler(prog, b, ins);
                if (bt_idx >= 0) {
                    or_off = (uint32_t)offs[bt_idx].abs_offset;
                }
            }
            payload[0] = (uint8_t)ins->line_mod;
            memcpy(payload + 1, instr_text, tlen);
            plen = (uint8_t)(1 + tlen);
            if (ins->line_mod == FGIR_LINE_MOD_TILDE) {
                memcpy(payload + plen, &or_off, 4);
                plen = (uint8_t)(plen + 4);
            }
            if (plen > 225) {
                snprintf(err, err_size, "assign too long");
                return -1;
            }
            if (emit_instr_site(ctx, code, OP_ASSIGN, payload, plen) != 0) {
                snprintf(err, err_size, "out of memory");
                return -1;
            }
            break;
        }
        case FGIR_LIST_PATH_DELETE: {
            size_t tlen = strlen(instr_text) + 1;
            uint8_t plen;

            if (tlen > 226) {
                snprintf(err, err_size, "list path delete too long");
                return -1;
            }
            plen = (uint8_t)tlen;
            if (emit_instr_site(ctx, code, OP_LIST_PATH_DELETE, instr_text, plen) != 0) {
                snprintf(err, err_size, "out of memory");
                return -1;
            }
            break;
        }
        case FGIR_FREE: {
            char var[64];
            uint8_t plen;
            if (flat_parse_free_varname(instr_text, var, sizeof var) != 0) {
                snprintf(err, err_size, "invalid free: %s", instr_text);
                return -1;
            }
            plen = (uint8_t)(strlen(var) + 1);
            if (emit_instr_site(ctx, code, OP_FREE, var, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_FREEZE: {
            char var[64];
            uint8_t plen;
            if (flat_parse_freeze_varname(instr_text, var, sizeof var) != 0) {
                snprintf(err, err_size, "invalid freeze: %s", instr_text);
                return -1;
            }
            plen = (uint8_t)(strlen(var) + 1);
            if (emit_instr_site(ctx, code, OP_FREEZE, var, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_PANIC_RESET:
            if (emit_instr_site(ctx, code, OP_PANIC_RESET, NULL, 0) != 0) {
                return -1;
            }
            break;
        case FGIR_PANIC_REASON: {
            char var[64];
            uint8_t plen;
            if (flat_parse_panic_reason_bind(instr_text, var, sizeof var) != 0) {
                snprintf(err, err_size, "invalid panicReason bind: %s", instr_text);
                return -1;
            }
            plen = (uint8_t)(strlen(var) + 1);
            if (emit_instr_site(ctx, code, OP_PANIC_REASON, var, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_PANIC_LOC: {
            char var[64];
            uint8_t plen;
            if (flat_parse_panic_loc_bind(instr_text, var, sizeof var) != 0) {
                snprintf(err, err_size, "invalid panicLoc bind: %s", instr_text);
                return -1;
            }
            plen = (uint8_t)(strlen(var) + 1);
            if (emit_instr_site(ctx, code, OP_PANIC_LOC, var, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_GUARD: {
            uint8_t payload[4 + FGIR_MAX_LINE];
            int bt_idx;
            uint32_t off32 = 0;
            uint8_t plen;
            bt_idx = find_guard_handler(prog, b, ins);
            if (bt_idx >= 0) {
                off32 = (uint32_t)offs[bt_idx].abs_offset;
            }
            memcpy(payload, &off32, 4);
            plen = (uint8_t)(4 + strlen(instr_text) + 1);
            memcpy(payload + 4, instr_text, strlen(instr_text) + 1);
            if (emit_instr_site(ctx, code, OP_GUARD, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_CALL: {
            uint8_t payload[4 + FGIR_MAX_LABEL];
            int tgt = find_block_idx(prog, ins->call_target);
            uint32_t off32 = 0;
            uint8_t plen;
            if (tgt < 0) {
                snprintf(err, err_size, "unknown call target %s", ins->call_target);
                return -1;
            }
            off32 = (uint32_t)offs[tgt].abs_offset;
            memcpy(payload, &off32, 4);
            memcpy(payload + 4, ins->call_out, strlen(ins->call_out) + 1);
            plen = (uint8_t)(4 + strlen(ins->call_out) + 1);
            if (emit_instr_site(ctx, code, OP_CALL, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_CALL_BLOCK: {
            uint8_t payload[FGIR_MAX_LABEL + 64];
            char dense_target[FGIR_MAX_LABEL];
            char dense_bind[64];
            const char *target = ins->call_target;
            const char *bind = ins->call_out;
            size_t elen, blen;
            uint8_t plen;
            int cb_rc = flat_fb_dense_lower_call_block(prog, b, ins, dense_target,
                                                        sizeof dense_target, dense_bind,
                                                        sizeof dense_bind);
            if (cb_rc < 0) {
                snprintf(err, err_size, "invalid structured dense call-block operands");
                return -1;
            }
            if (cb_rc > 0) {
                target = dense_target;
                bind = dense_bind;
            }
            elen = strlen(target) + 1;
            blen = strlen(bind) + 1;
            if (elen + blen > sizeof payload) {
                snprintf(err, err_size, "call block expression too long");
                return -1;
            }
            memcpy(payload, target, elen);
            memcpy(payload + elen, bind, blen);
            plen = (uint8_t)(elen + blen);
            if (emit_instr_site(ctx, code, OP_CALL_BLOCK, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_JUMP: {
            uint8_t payload[4];
            int tgt = find_block_idx(prog, ins->call_target);
            uint32_t off32 = 0;
            if (tgt < 0) {
                snprintf(err, err_size, "unknown jump target %s", ins->call_target);
                return -1;
            }
            if (ins->call_target[0] == '\0') {
                snprintf(err, err_size, "jump requires #block target");
                return -1;
            }
            off32 = (uint32_t)offs[tgt].abs_offset;
            memcpy(payload, &off32, 4);
            if (emit_instr_site(ctx, code, OP_JUMP, payload, 4) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_FOREACH: {
            uint8_t payload[4 + FGIR_MAX_LINE];
            int tgt = loop_block_compile_idx(prog, ins->foreach_block);
            uint32_t off32 = 0;
            uint8_t plen = (uint8_t)(4 + strlen(instr_text) + 1);
            if (ins->foreach_item[0] == '\0' || ins->foreach_block[0] == '\0') {
                snprintf(err, err_size, "invalid foreach: %s", instr_text);
                return -1;
            }
            if (tgt < 0) {
                off32 = 0;
            } else {
                off32 = (uint32_t)offs[tgt].abs_offset;
            }
            memcpy(payload, &off32, 4);
            memcpy(payload + 4, instr_text, strlen(instr_text) + 1);
            if (emit_instr_site(ctx, code, OP_FOREACH, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_FOR: {
            uint8_t payload[4 + FGIR_MAX_LINE];
            int tgt = loop_block_compile_idx(prog, ins->foreach_block);
            uint32_t off32 = 0;
            uint8_t plen = (uint8_t)(4 + strlen(instr_text) + 1);
            if (ins->for_limit[0] == '\0' || ins->foreach_item[0] == '\0' ||
                ins->foreach_block[0] == '\0') {
                snprintf(err, err_size, "invalid for: %s", instr_text);
                return -1;
            }
            if (flat_number_is_negative_literal_token(ins->for_limit)) {
                snprintf(err, err_size, "for: negative ntimes literal: %s", instr_text);
                return -1;
            }
            if (tgt < 0) {
                off32 = 0;
            } else {
                off32 = (uint32_t)offs[tgt].abs_offset;
            }
            memcpy(payload, &off32, 4);
            memcpy(payload + 4, instr_text, strlen(instr_text) + 1);
            if (emit_instr_site(ctx, code, OP_FOR, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_WHILE:
        case FGIR_DOWHILE: {
            uint8_t payload[4 + 1 + FGIR_MAX_LINE];
            size_t clen;
            int tgt = loop_block_compile_idx(prog, ins->foreach_block);
            uint32_t off32 = 0;
            uint8_t plen;
            OpCode opc = (ins->kind == FGIR_DOWHILE) ? OP_DOWHILE : OP_WHILE;

            if (ins->loop_cond[0] == '\0' || ins->foreach_block[0] == '\0') {
                snprintf(err, err_size, "invalid while/dowhile: %s", instr_text);
                return -1;
            }
            clen = strlen(ins->loop_cond);
            if (clen + 6 > sizeof payload) {
                snprintf(err, err_size, "while/dowhile condition too long");
                return -1;
            }
            if (tgt < 0) {
                off32 = 0;
            } else {
                off32 = (uint32_t)offs[tgt].abs_offset;
            }
            memcpy(payload, &off32, 4);
            payload[4] = ins->loop_cond_is_var ? (uint8_t)1 : (uint8_t)0;
            memcpy(payload + 5, ins->loop_cond, clen + 1);
            plen = (uint8_t)(5 + clen + 1);
            if (emit_instr_site(ctx, code, opc, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_LOOP: {
            uint8_t payload[4];
            int tgt = loop_block_compile_idx(prog, ins->foreach_block);
            uint32_t off32 = 0;

            if (ins->foreach_block[0] == '\0') {
                snprintf(err, err_size, "invalid loop: %s", instr_text);
                return -1;
            }
            if (tgt < 0) {
                off32 = 0;
            } else {
                off32 = (uint32_t)offs[tgt].abs_offset;
            }
            memcpy(payload, &off32, 4);
            if (emit_instr_site(ctx, code, OP_LOOP, payload, 4) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_IO: {
            uint8_t payload[2 + FGIR_MAX_LINE + 64 + 5];
            uint16_t native_id;
            char inner[FGIR_MAX_LINE];
            size_t il;
            size_t bl;
            size_t total;
            uint8_t plen;
            uint32_t or_off = 0;

            {
                char nerr[256];
                nerr[0] = '\0';
                if (flat_native_split_call_prog(instr_text, prog, prog->blocks[bi].native_unit_index,
                                                &native_id, inner, sizeof inner, nerr,
                                                sizeof nerr) != 0) {
                    if (nerr[0]) {
                        snprintf(err, err_size, "%s", nerr);
                    } else {
                        snprintf(err, err_size, "unknown native call: %s", instr_text);
                    }
                    return -1;
                }
            }
            if (ins->line_mod == FGIR_LINE_MOD_TILDE) {
                int bt_idx = find_guard_handler(prog, b, ins);
                if (bt_idx >= 0) {
                    or_off = (uint32_t)offs[bt_idx].abs_offset;
                }
            }
            il = strlen(inner) + 1;
            bl = strlen(ins->call_out) + 1;
            total = 2 + il + bl + 1 + 4;
            if (total > sizeof payload || total > 255) {
                snprintf(err, err_size, "native payload too long");
                return -1;
            }
            payload[0] = (uint8_t)(native_id & 0xffu);
            payload[1] = (uint8_t)((native_id >> 8) & 0xffu);
            memcpy(payload + 2, inner, il);
            memcpy(payload + 2 + il, ins->call_out, bl);
            payload[2 + il + bl] = (uint8_t)ins->line_mod;
            memcpy(payload + 2 + il + bl + 1, &or_off, 4);
            plen = (uint8_t)total;
            if (emit_instr_site(ctx, code, OP_NATIVE, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_RAISE_PANIC: {
            uint8_t payload[4];
            int pidx;
            uint32_t off32 = 0;
            pidx = find_panic_handler(prog, b, ins);
            if (pidx < 0) {
                pidx = find_block_idx(prog, "#panic.any");
            }
            if (pidx >= 0) {
                off32 = (uint32_t)offs[pidx].abs_offset;
            }
            memcpy(payload, &off32, 4);
            if (emit_instr_site(ctx, code, OP_PANIC, payload, 4) != 0) {
                return -1;
            }
            break;
        }
        case FGIR_FUNC_CALL_VM: {
            const FgirFunction *fn = NULL;
            uint8_t payload[255];
            size_t pos = 0;
            uint16_t fi;
            int pi;
            uint8_t plen;
            uint8_t argc = 0;

            if (ins->func_resolved_index >= 0) {
                fn = flat_func_at(prog, ins->func_resolved_index);
            } else if (!ins->func_call_dynamic_tag) {
                fn = flat_func_find(prog, ins->func_name);
            }
            if (ins->func_call_dynamic_tag) {
                char argbuf[FGIR_MAX_LINE];
                char argtok[FGIR_MAX_FUNC_PARAMS][64];
                int ac = 0;

                snprintf(argbuf, sizeof argbuf, "%s", ins->func_args);
                if (flat_func_split_param_list(argbuf, argtok, FGIR_MAX_FUNC_PARAMS, &ac) != 0) {
                    snprintf(err, err_size, "call vm: too many arguments");
                    return -1;
                }
                argc = (uint8_t)ac;
                for (pi = 0; pi < prog->function_count; pi++) {
                    if (strcmp(prog->functions[pi].name, ins->func_name) == 0 &&
                        prog->functions[pi].param_count == (int)argc) {
                        fn = &prog->functions[pi];
                        break;
                    }
                }
                fi = (uint16_t)FLAT_FUNC_CALL_FI_DYNAMIC;
            } else {
                if (!fn) {
                    snprintf(err, err_size, "call vm: unknown function %s", ins->func_name);
                    return -1;
                }
                fi = (uint16_t)(ins->func_resolved_index >= 0 ? ins->func_resolved_index
                                                             : flat_func_index(prog, ins->func_name));
                argc = (uint8_t)fn->param_count;
            }
            if (!fn) {
                snprintf(err, err_size, "call vm: unknown function %s", ins->func_name);
                return -1;
            }
            if (fi != FLAT_FUNC_CALL_FI_DYNAMIC && fi >= (uint16_t)prog->function_count) {
                snprintf(err, err_size, "call vm: bad function index");
                return -1;
            }
            if (pos + 4 >= sizeof payload) {
                return -1;
            }
            memcpy(payload + pos, &fi, 2);
            pos += 2;
            payload[pos++] = argc;
            payload[pos++] = (uint8_t)(fn->is_global_executor ? 1 : 0);
            if (fi == FLAT_FUNC_CALL_FI_DYNAMIC) {
                size_t nl = strlen(ins->func_name) + 1;
                size_t tl = strlen(ins->func_call_tag_expr) + 1;
                if (pos + nl + tl > sizeof payload) {
                    snprintf(err, err_size, "call vm payload too long");
                    return -1;
                }
                memcpy(payload + pos, ins->func_name, nl);
                pos += nl;
                memcpy(payload + pos, ins->func_call_tag_expr, tl);
                pos += tl;
            }
            {
                int ri;
                for (ri = 0; ri < fn->return_count; ri++) {
                    size_t rl;
                    const char *cr =
                        (ri < ins->func_ret_count) ? ins->func_rets[ri] : fn->return_names[ri];
                    if (cr[0] == '\0') {
                        snprintf(err, err_size, "call vm: bad return bind %s", fn->name);
                        return -1;
                    }
                    rl = strlen(cr) + 1;
                    if (pos + rl > sizeof payload) {
                        snprintf(err, err_size, "call vm payload too long");
                        return -1;
                    }
                    memcpy(payload + pos, cr, rl);
                    pos += rl;
                }
            }
            for (pi = 0; pi < fn->param_count; pi++) {
                size_t nl = strlen(fn->params[pi]) + 1;
                if (pos + nl > sizeof payload) {
                    snprintf(err, err_size, "call vm payload too long");
                    return -1;
                }
                memcpy(payload + pos, fn->params[pi], nl);
                pos += nl;
            }
            if (pos > 255) {
                snprintf(err, err_size, "call vm payload too long");
                return -1;
            }
            plen = (uint8_t)pos;
            if (emit_instr_site(ctx, code, OP_CALL_FUNCTION, payload, plen) != 0) {
                return -1;
            }
            break;
        }
        default:
            snprintf(err, err_size, "unsupported instruction");
            return -1;
        }
    }
    /* #main is the program entry block. If helper/handler blocks follow it in
     * the bytecode stream, an implicit end of #main must complete the program
     * rather than fall through into the next block (notably a local #or).
     * Explicit terminals retain their existing behavior. */
    if (strcmp(b->label, "#main") == 0 && bi != prog->block_count - 1 &&
        !fgir_block_ends_control(b)) {
        if (emit_instr_site(ctx, code, OP_OK, NULL, 0) != 0) return -1;
    }
    if (ctx) ctx->emit_panic_sites = NULL;
    return 0;
}

static size_t measure_block(FlatCompileContext *ctx, const FgirProgram *prog, int bi) {
    EmitBuf tmp = {0};
    BlockOff *dummy = NULL;
    char err[64];
    size_t n;

    dummy = calloc((size_t)prog->block_count, sizeof(BlockOff));
    if (!dummy) {
        return 0;
    }
    emit_block_code(ctx, &tmp, prog, bi, dummy, 0, NULL, err, sizeof err);
    n = tmp.len;
    free(dummy);
    free(tmp.buf);
    return n;
}

static void fb7_store_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

/* FNUN keeps the existing FB6 declaration/alias scope model. The block map is
 * reordered to match FB7's canonical #main-first block order. */
static int flat_fb7_build_fnun(const FgirProgram *prog, const FgirBlock **ordered,
                               uint8_t **data_out, size_t *len_out,
                               char *err, size_t err_size) {
    size_t len = 8u, pos = 0;
    uint8_t *data;
    int ui, di, bi;
    *data_out = NULL;
    *len_out = 0;
    if (prog->native_unit_count == 0) return 0;
    if (prog->native_unit_count < 0 || prog->native_unit_count > FGIR_MAX_NATIVE_UNITS ||
        !prog->native_units || prog->block_count <= 0 || prog->block_count > UINT16_MAX) {
        snprintf(err, err_size, "invalid FB7 native-unit catalog");
        return -1;
    }
    for (ui = 0; ui < prog->native_unit_count; ++ui) {
        const FgirNativeUnit *u = &prog->native_units[ui];
        if (u->decl_count < 0 || u->decl_count > FGIR_MAX_OPTIONAL_NATIVES) {
            snprintf(err, err_size, "invalid FB7 native declaration count in unit %d", ui);
            return -1;
        }
        len += 1u;
        for (di = 0; di < u->decl_count; ++di) {
            size_t ml = strlen(u->decls[di].module), al = strlen(u->decls[di].alias);
            if (ml == 0 || ml >= FGIR_NATIVE_MODULE_LEN || al >= FGIR_NATIVE_ALIAS_LEN ||
                ml > UINT8_MAX || al > UINT8_MAX || len > SIZE_MAX - ml - al - 2u) {
                snprintf(err, err_size, "invalid FB7 native declaration in unit %d", ui);
                return -1;
            }
            len += ml + al + 2u;
        }
    }
    if (len > SIZE_MAX - (size_t)prog->block_count) {
        snprintf(err, err_size, "FB7 FNUN section size overflow");
        return -1;
    }
    len += (size_t)prog->block_count;
    data = (uint8_t *)calloc(len, 1u);
    if (!data) {
        snprintf(err, err_size, "out of memory building FB7 FNUN section");
        return -1;
    }
    /* Existing FB6 FNUN wire representation: magic, unit count, declarations,
     * block count, then one unit index per block. */
    data[pos++] = (uint8_t)(FLAT_FB_FNUN_MAGIC & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_FNUN_MAGIC >> 8) & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_FNUN_MAGIC >> 16) & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_FNUN_MAGIC >> 24) & 0xffu);
    fb7_store_u16le(data + pos, (uint16_t)prog->native_unit_count); pos += 2u;
    for (ui = 0; ui < prog->native_unit_count; ++ui) {
        const FgirNativeUnit *u = &prog->native_units[ui];
        data[pos++] = (uint8_t)u->decl_count;
        for (di = 0; di < u->decl_count; ++di) {
            size_t ml = strlen(u->decls[di].module), al = strlen(u->decls[di].alias);
            data[pos++] = (uint8_t)ml;
            memcpy(data + pos, u->decls[di].module, ml); pos += ml;
            data[pos++] = (uint8_t)al;
            if (al) { memcpy(data + pos, u->decls[di].alias, al); pos += al; }
        }
    }
    fb7_store_u16le(data + pos, (uint16_t)prog->block_count); pos += 2u;
    for (bi = 0; bi < prog->block_count; ++bi) {
        int original = (int)(ordered[bi] - prog->blocks);
        int unit = prog->blocks[original].native_unit_index;
        if (unit < 0 || unit >= prog->native_unit_count || unit > UINT8_MAX) {
            free(data);
            snprintf(err, err_size, "invalid native-unit mapping for FB7 block %s", ordered[bi]->label);
            return -1;
        }
        data[pos++] = (uint8_t)unit;
    }
    if (pos != len) { free(data); snprintf(err, err_size, "internal FB7 FNUN size mismatch"); return -1; }
    *data_out = data;
    *len_out = len;
    return 0;
}

/* FNAT is the process-independent authorization manifest consumed by the
 * optional-native plugin host. It is the de-duplicated union of declared
 * non-core modules; aliases remain exclusively in FNUN. */
static int flat_fb7_build_fnat(const FgirProgram *prog, uint8_t **data_out,
                               size_t *len_out, char *err, size_t err_size) {
    char modules[FGIR_MAX_OPTIONAL_NATIVES][FGIR_NATIVE_MODULE_LEN];
    int count = 0, ui, di, j;
    size_t len = 6u, pos = 0;
    uint8_t *data;
    *data_out = NULL;
    *len_out = 0;
    for (ui = 0; ui < prog->native_unit_count; ++ui) {
        for (di = 0; di < prog->native_units[ui].decl_count; ++di) {
            const char *module = prog->native_units[ui].decls[di].module;
            size_t ml = strlen(module);
            if (!ml || ml >= FGIR_NATIVE_MODULE_LEN) {
                snprintf(err, err_size, "invalid FB7 native module name");
                return -1;
            }
            if (flat_native_is_core_module(module)) continue;
            for (j = 0; j < count; ++j) if (strcmp(modules[j], module) == 0) break;
            if (j != count) continue;
            if (count >= FGIR_MAX_OPTIONAL_NATIVES || len > SIZE_MAX - ml - 2u) {
                snprintf(err, err_size, "FB7 optional native manifest limit exceeded");
                return -1;
            }
            snprintf(modules[count++], FGIR_NATIVE_MODULE_LEN, "%s", module);
            len += ml + 2u; /* module length/name + empty alias length */
        }
    }
    if (!count) return 0;
    data = (uint8_t *)calloc(len, 1u);
    if (!data) { snprintf(err, err_size, "out of memory building FB7 FNAT section"); return -1; }
    fb7_store_u16le(data + pos, (uint16_t)count); pos += 2u;
    for (j = 0; j < count; ++j) {
        size_t ml = strlen(modules[j]);
        data[pos++] = (uint8_t)ml;
        memcpy(data + pos, modules[j], ml); pos += ml;
        data[pos++] = 0; /* canonical union entries intentionally carry no alias */
    }
    data[pos++] = (uint8_t)(FLAT_FB_TAIL_MAGIC & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_TAIL_MAGIC >> 8) & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_TAIL_MAGIC >> 16) & 0xffu);
    data[pos++] = (uint8_t)((FLAT_FB_TAIL_MAGIC >> 24) & 0xffu);
    if (pos != len) { free(data); snprintf(err, err_size, "internal FB7 FNAT size mismatch"); return -1; }
    *data_out = data;
    *len_out = len;
    return 0;
}

typedef struct {
    char module[FGIR_NATIVE_MODULE_LEN];
    char function[32];
} FlatFb7NativeSymbol;

static int flat_fb7_native_symbol_add(FlatFb7NativeSymbol **items, size_t *count,
                                      size_t *capacity, const char *module,
                                      const char *function, uint32_t *index_out) {
    size_t i;
    FlatFb7NativeSymbol *next;
    if (!items || !count || !capacity || !module || !function || !index_out ||
        !module[0] || !function[0] || strlen(module) >= FGIR_NATIVE_MODULE_LEN ||
        strlen(function) >= sizeof((*items)[0].function)) return -1;
    for (i = 0; i < *count; ++i) {
        if (strcmp((*items)[i].module, module) == 0 &&
            strcmp((*items)[i].function, function) == 0) {
            *index_out = (uint32_t)i;
            return 0;
        }
    }
    if (*count >= UINT32_MAX) return -1;
    if (*count == *capacity) {
        size_t grown = *capacity ? *capacity * 2u : 16u;
        if (grown < *capacity || grown > SIZE_MAX / sizeof(**items)) return -1;
        next = (FlatFb7NativeSymbol *)realloc(*items, grown * sizeof(**items));
        if (!next) return -1;
        *items = next;
        *capacity = grown;
    }
    snprintf((*items)[*count].module, sizeof((*items)[*count].module), "%s", module);
    snprintf((*items)[*count].function, sizeof((*items)[*count].function), "%s", function);
    *index_out = (uint32_t)*count;
    (*count)++;
    return 0;
}

static int flat_fb7_parse_native_call_parts(const char *line, char *module, size_t module_sz,
                                           char *function, size_t function_sz,
                                           char *args, size_t args_sz) {
    char inner[FGIR_MAX_LINE];
    if (!line || !module || !function || !args) return -1;
  if (flat_native_parse_dotted_call(line, module, module_sz, function, function_sz, inner,
                                    sizeof inner) != 0) {
        return -1;
    }
    snprintf(args, args_sz, "%s", inner);
    return 0;
}

static int flat_fb7_build_natv(const FlatFb7NativeSymbol *items, size_t count,
                               uint8_t **data_out, size_t *len_out,
                               char *err, size_t err_size) {
    size_t len = 8u, pos = 0, i;
    uint8_t *data;
    *data_out = NULL; *len_out = 0;
    if (!count) return 0;
    if (!items || count > UINT32_MAX) {
        snprintf(err, err_size, "invalid FB7 NATV native symbol catalog"); return -1;
    }
    for (i = 0; i < count; ++i) {
        size_t ml = strlen(items[i].module), fl = strlen(items[i].function);
        if (!ml || ml >= FGIR_NATIVE_MODULE_LEN || !fl || fl >= sizeof items[i].function ||
            len > SIZE_MAX - ml - fl - 2u) {
            snprintf(err, err_size, "invalid FB7 NATV symbol %zu", i); return -1;
        }
        len += ml + fl + 2u;
    }
    data = (uint8_t *)calloc(len, 1u);
    if (!data) { snprintf(err, err_size, "out of memory building FB7 NATV"); return -1; }
    data[pos++] = 'N'; data[pos++] = 'A'; data[pos++] = 'T'; data[pos++] = 'V';
    data[pos++] = (uint8_t)(count & 0xffu);
    data[pos++] = (uint8_t)((count >> 8) & 0xffu);
    data[pos++] = (uint8_t)((count >> 16) & 0xffu);
    data[pos++] = (uint8_t)((count >> 24) & 0xffu);
    for (i = 0; i < count; ++i) {
        size_t ml = strlen(items[i].module), fl = strlen(items[i].function);
        data[pos++] = (uint8_t)ml; memcpy(data + pos, items[i].module, ml); pos += ml;
        data[pos++] = (uint8_t)fl; memcpy(data + pos, items[i].function, fl); pos += fl;
    }
    if (pos != len) { free(data); snprintf(err, err_size, "internal FB7 NATV size mismatch"); return -1; }
    *data_out = data; *len_out = len;
    return 0;
}

static int flat_fb7_build_ffun(const FgirProgram *prog, uint8_t **data_out, size_t *len_out,
                               char *err, size_t err_size) {
    FlatFbFunctionEntry *entries = NULL;
    FILE *tmp = NULL;
    long end_pos;
    uint8_t *data = NULL;
    int fi;
    *data_out = NULL;
    *len_out = 0;
    if (!prog || prog->function_count <= 0) return 0;
    if (prog->function_count > UINT16_MAX) {
        snprintf(err, err_size, "invalid FB7 function catalog");
        return -1;
    }
    entries = (FlatFbFunctionEntry *)calloc((size_t)prog->function_count, sizeof(*entries));
    if (!entries) { snprintf(err, err_size, "out of memory building FB7 FFUN"); return -1; }
    for (fi = 0; fi < prog->function_count; ++fi) {
        const FgirFunction *fn = &prog->functions[fi];
        int bi, pi, ri;
        snprintf(entries[fi].name, sizeof entries[fi].name, "%s", fn->name);
        entries[fi].return_count = (uint8_t)fn->return_count;
        for (ri = 0; ri < fn->return_count; ++ri) {
            snprintf(entries[fi].return_names[ri], sizeof entries[fi].return_names[ri], "%s", fn->return_names[ri]);
            entries[fi].return_has_type_arr[ri] = fn->return_has_type_arr[ri];
            snprintf(entries[fi].return_type_spec_arr[ri], sizeof entries[fi].return_type_spec_arr[ri], "%s", fn->return_type_spec_arr[ri]);
        }
        snprintf(entries[fi].return_name, sizeof entries[fi].return_name, "%s", fn->return_name);
        entries[fi].param_count = (uint8_t)fn->param_count;
        entries[fi].func_vcx_slots = fn->func_vcx_slots;
        entries[fi].return_has_type = fn->return_has_type;
        snprintf(entries[fi].return_type_spec, sizeof entries[fi].return_type_spec, "%s", fn->return_type_spec);
        for (pi = 0; pi < fn->param_count; ++pi) {
            entries[fi].param_has_type[pi] = fn->param_has_type[pi];
            snprintf(entries[fi].param_type_spec[pi], sizeof entries[fi].param_type_spec[pi], "%s", fn->param_type_spec[pi]);
        }
        entries[fi].def_tag_has_section = fn->def_tag_has_section;
        snprintf(entries[fi].def_tag_canonical, sizeof entries[fi].def_tag_canonical, "%s", fn->def_tag_canonical);
        entries[fi].impl_block_id = UINT32_MAX;
        entries[fi].executor_block_id = UINT32_MAX;
        for (bi = 0; bi < prog->block_count; ++bi) {
            if (strcmp(prog->blocks[bi].label, fn->impl_label) == 0)
                entries[fi].impl_block_id = (uint32_t)block_id_for(&prog->blocks[bi]);
            if (strcmp(prog->blocks[bi].label, fn->executor_label) == 0)
                entries[fi].executor_block_id = (uint32_t)block_id_for(&prog->blocks[bi]);
        }
        /* A function definition may be compiled as metadata before its executor
         * is linked into this translation unit.  Keep the declared executor
         * label's stable block ID in FFUN; invocation will still fail through
         * the normal VM block lookup if the executor is genuinely unavailable.
         * The implementation body, unlike the executor, must always exist. */
        if (entries[fi].impl_block_id == UINT32_MAX) {
            free(entries);
            snprintf(err, err_size, "FB7 function %s references a missing implementation block", fn->name);
            return -1;
        }
        if (entries[fi].executor_block_id == UINT32_MAX && fn->executor_label[0])
            entries[fi].executor_block_id = hash_label_u32(fn->executor_label);
    }
    tmp = tmpfile();
    if (!tmp || flat_fb_write_ffun_section(tmp, (uint16_t)prog->function_count, entries) != 0 ||
        (end_pos = ftell(tmp)) < 0 || fseek(tmp, 0, SEEK_SET) != 0) {
        if (tmp) fclose(tmp);
        free(entries);
        snprintf(err, err_size, "unable to build FB7 FFUN section");
        return -1;
    }
    data = (uint8_t *)malloc((size_t)end_pos);
    if (!data || fread(data, 1u, (size_t)end_pos, tmp) != (size_t)end_pos) {
        free(data); fclose(tmp); free(entries);
        snprintf(err, err_size, "unable to read FB7 FFUN section");
        return -1;
    }
    fclose(tmp);
    free(entries);
    *data_out = data;
    *len_out = (size_t)end_pos;
    return 0;
}

static int flat_compile_fgir_v7_executable(const FgirProgram *prog, const char *out_path,
                                         const FlatSchemaCatalog *schemas,
                                         char *err, size_t err_size) {
    FlatFbV7CodeBlock *blocks = NULL;
    FlatFbV7CodeInstruction *instructions = NULL;
    FlatFbV7CodeOperand *operands = NULL;
    FlatFbV7CodeConstant *constants = NULL;
    uint8_t **owned_const_data = NULL;
    FlatFbV7Code code;
    FlatFbV7Section sections[11];
    FlatFbBlockParams *bpar = NULL;
    uint8_t *bpar_data = NULL;
    size_t bpar_len = 0;
    const FgirBlock **ordered = NULL;
    uint32_t *fgir_to_code = NULL;
    char (*labels)[FGIR_MAX_LABEL] = NULL;
    char (*panic_locs)[FLAT_PANIC_LOC_MAX] = NULL;
    size_t *instr_legacy_ips = NULL;
    uint8_t *label_data = NULL, *plin_data = NULL, *fnun_data = NULL, *fnat_data = NULL, *natv_data = NULL, *schm_data = NULL, *ffun_data = NULL;
    uint8_t *jbmx_data = NULL;
    uint8_t *plmt_data = NULL;
    size_t jbmx_len = 0;
    size_t plmt_len = 0;
    uint32_t *jbmx_limits = NULL;
    size_t fnun_len = 0, fnat_len = 0, natv_len = 0, schm_len = 0, ffun_len = 0;
    FlatFb7NativeSymbol *native_symbols = NULL;
    size_t native_symbol_count = 0, native_symbol_capacity = 0;
    size_t label_len = 6u, plin_len = 8u, legacy_ip = 48u;
    uint32_t panic_site_count = 0;
    uint32_t instruction_count = 0, operand_count = 0, constant_count = 0;
    uint32_t var_slots = 0;
    uint8_t *payload = NULL;
    size_t payload_len = 0;
    FILE *f = NULL;
    int bi, i, rc = -1;
    if (!prog || !prog->blocks || prog->block_count < 1 ||
        prog->block_count > FGIR_MAX_BLOCKS || prog->main_index < 0 ||
        prog->main_index >= prog->block_count ||
        prog->native_unit_count < 0 || prog->native_unit_count > FGIR_MAX_NATIVE_UNITS ||
        (prog->native_unit_count > 0 && !prog->native_units) ||
        prog->blocks[prog->main_index].param_count != 0 ||
        strcmp(prog->blocks[prog->main_index].label, "#main") != 0) {
        snprintf(err, err_size,
                 "FB7 executable requires #main and blocks without direct block parameters");
        return -1;
    }
    if (validate_free_in_program(prog, schemas, err, err_size) != 0) return -1;
    if (flat_native_use_validate_program(prog, err, err_size) != 0 ||
        flat_native_tag_validate_program(prog, err, err_size) != 0) return -1;
    if (count_var_slots(prog, schemas, &var_slots, err, err_size) != 0) return -1;

    ordered = (const FgirBlock **)calloc((size_t)prog->block_count, sizeof(*ordered));
    fgir_to_code = (uint32_t *)calloc((size_t)prog->block_count, sizeof(*fgir_to_code));
    blocks = (FlatFbV7CodeBlock *)calloc((size_t)prog->block_count, sizeof(*blocks));
    labels = (char (*)[FGIR_MAX_LABEL])calloc((size_t)prog->block_count, sizeof(*labels));
    if (!ordered || !fgir_to_code || !blocks || !labels) {
        snprintf(err, err_size, "out of memory");
        goto done;
    }
    ordered[0] = &prog->blocks[prog->main_index];
    for (bi = 0; bi < prog->block_count; ++bi) {
        const FgirBlock *b = &prog->blocks[bi];
        int is_function_impl = 0;
        int fi;
        if (bi == prog->main_index) continue;
        for (fi = 0; fi < prog->function_count; ++fi) {
            if (strcmp(b->label, prog->functions[fi].impl_label) == 0) {
                is_function_impl = 1;
                break;
            }
        }
        if (b->label[0] != '#' && !is_function_impl) {
            snprintf(err, err_size,
                     "FB7-v21 additional blocks must have a #label or be a function implementation (got %s)",
                     b->label);
            goto done;
        }
        ordered[bi < prog->main_index ? bi + 1 : bi] = b;
    }
    /* The permutation above places #main first while preserving the other block order. */
    if (flat_fb7_build_fnun(prog, ordered, &fnun_data, &fnun_len, err, err_size) != 0 ||
        flat_fb7_build_fnat(prog, &fnat_data, &fnat_len, err, err_size) != 0) goto done;
    for (bi = 0; bi < prog->block_count; ++bi) {
        int original = (int)(ordered[bi] - prog->blocks);
        fgir_to_code[original] = (uint32_t)bi;
        snprintf(labels[bi], FGIR_MAX_LABEL, "%s", ordered[bi]->label);
        if (!ordered[bi]->instr || ordered[bi]->instr_count < 1) {
            snprintf(err, err_size, "FB7-v21 block %s is empty", ordered[bi]->label);
            goto done;
        }
        if ((uint64_t)instruction_count + (uint32_t)ordered[bi]->instr_count > 1000000u) {
            snprintf(err, err_size, "FB7-v21 instruction limit exceeded");
            goto done;
        }
        instruction_count += (uint32_t)ordered[bi]->instr_count;
        if (bi == 0 && prog->block_count > 1 &&
            !fgir_block_ends_control(ordered[bi])) {
            instruction_count++;
        }
    }
    if (flat_fb7_build_ffun(prog, &ffun_data, &ffun_len, err, err_size) != 0) goto done;
    instructions = (FlatFbV7CodeInstruction *)calloc(instruction_count, sizeof(*instructions));
    operands = (FlatFbV7CodeOperand *)calloc((size_t)instruction_count * 5u, sizeof(*operands));
    constants = (FlatFbV7CodeConstant *)calloc((size_t)instruction_count * 3u, sizeof(*constants));
    owned_const_data = (uint8_t **)calloc((size_t)instruction_count * 3u, sizeof(*owned_const_data));
    panic_locs = (char (*)[FLAT_PANIC_LOC_MAX])calloc(instruction_count, sizeof(*panic_locs));
    instr_legacy_ips = (size_t *)calloc(instruction_count, sizeof(*instr_legacy_ips));
    if (!instructions || !operands || !constants || !owned_const_data || !panic_locs || !instr_legacy_ips) {
        snprintf(err, err_size, "out of memory");
        goto done;
    }

    instruction_count = 0;
    for (bi = 0; bi < prog->block_count; ++bi) {
        const FgirBlock *b = ordered[bi];
        uint32_t block_first = instruction_count;
        for (i = 0; i < b->instr_count; ++i) {
            const FgirInstr *ins = &b->instr[i];
            char dense_text[FGIR_MAX_LINE];
            const char *text = ins->text;
            int dense_rc = flat_fb_dense_lower_text(prog, b, ins, dense_text,
                                                     sizeof dense_text);
            FlatFbV7CodeInstruction *out = &instructions[instruction_count];
            if (dense_rc < 0) {
                snprintf(err, err_size, "invalid structured dense operands in %s instruction %d", b->label, ins->index);
                goto done;
            }
            if (dense_rc > 0) text = dense_text;
            out->first_operand = operand_count;
            out->source_line = (uint32_t)ins->index;

            if (ins->kind == FGIR_IO || ins->dense_op == FGIR_DENSE_OP_NA) {
                char native_line[FGIR_MAX_LINE], bind_name[64], module[FGIR_NATIVE_MODULE_LEN];
                char function[32], args[FGIR_MAX_LINE], inner[FGIR_MAX_LINE], nerr[256];
                char *arrow;
                uint16_t native_id;
                uint32_t native_symbol;
                size_t bind_len, args_len;
                int handler = -1;
                FlatFbV7CodeOperand *native_op, *args_op, *mod_op, *bind_op;
                FlatFbV7CodeConstant *args_k, *bind_k;
                snprintf(native_line, sizeof native_line, "%s", text);
                snprintf(bind_name, sizeof bind_name, "%s", ins->call_out);
                if (ins->dense_op == FGIR_DENSE_OP_NA && (arrow = strstr(native_line, " -> ")) != NULL) {
                    *arrow = '\0';
                    snprintf(bind_name, sizeof bind_name, "%s", arrow + 4);
                }
                if (ins->line_mod != FGIR_LINE_MOD_NONE && ins->line_mod != FGIR_LINE_MOD_Q &&
                    ins->line_mod != FGIR_LINE_MOD_TILDE) {
                    snprintf(err, err_size, "unsupported native line modifier in FB7-v21"); goto done;
                }
                if (flat_fb7_parse_native_call_parts(native_line, module, sizeof module,
                                                     function, sizeof function, args, sizeof args) != 0) {
                    snprintf(err, err_size, "invalid FB7 native call expression: %s", native_line); goto done;
                }
                nerr[0] = '\0';
                if (flat_native_split_call_prog(native_line, prog, b->native_unit_index,
                                                &native_id, inner, sizeof inner, nerr,
                                                sizeof nerr) != 0) {
                    snprintf(err, err_size, "%s", nerr[0] ? nerr : "invalid native call"); goto done;
                }
                (void)native_id; /* Registry IDs are deliberately not serialized in FB7. */
                if (flat_fb7_native_symbol_add(&native_symbols, &native_symbol_count,
                                               &native_symbol_capacity, module, function,
                                               &native_symbol) != 0) {
                    snprintf(err, err_size, "unable to add FB7 native symbol"); goto done;
                }
                bind_len = strlen(bind_name); args_len = strlen(inner);
                if (bind_len >= sizeof bind_name || args_len >= FGIR_MAX_LINE ||
                    2u + args_len + 1u + bind_len + 1u + 1u + 4u > UINT8_MAX) {
                    snprintf(err, err_size, "FB7-v21 native call payload is too large"); goto done;
                }
                out->opcode = FB7_OP_NATIVE;
                out->operand_count = 4;
                native_op = &operands[operand_count++];
                args_op = &operands[operand_count++];
                mod_op = &operands[operand_count++];
                bind_op = &operands[operand_count++];
                native_op->kind = FB7_OPERAND_NATIVE; native_op->value = native_symbol;
                args_op->kind = FB7_OPERAND_CONST; args_op->value = constant_count;
                args_k = &constants[constant_count];
                args_k->kind = FB7_CONST_UTF8; args_k->length = (uint32_t)args_len;
                if (args_len) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(args_len);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], inner, args_len);
                    args_k->data = owned_const_data[constant_count];
                } else args_k->data = (const uint8_t *)"";
                constant_count++;
                mod_op->kind = FB7_OPERAND_I64; mod_op->value = (uint64_t)(int64_t)ins->line_mod;
                bind_op->kind = FB7_OPERAND_CONST; bind_op->value = constant_count;
                bind_k = &constants[constant_count];
                bind_k->kind = FB7_CONST_UTF8; bind_k->length = (uint32_t)bind_len;
                if (bind_len) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(bind_len);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], bind_name, bind_len);
                    bind_k->data = owned_const_data[constant_count];
                } else bind_k->data = (const uint8_t *)"";
                constant_count++;
                if (ins->line_mod == FGIR_LINE_MOD_TILDE) {
                    handler = find_guard_handler(prog, b, ins);
                    if (handler >= 0) {
                        FlatFbV7CodeOperand *hop = &operands[operand_count++];
                        hop->kind = FB7_OPERAND_BLOCK; hop->value = fgir_to_code[handler];
                        out->operand_count++;
                    }
                }
            } else if (ins->kind == FGIR_CALL) {
                int target = find_block_idx(prog, ins->call_target);
                size_t bind_len = strlen(ins->call_out);
                FlatFbV7CodeOperand *target_op, *bind_op;
                FlatFbV7CodeConstant *bind_k;
                if (target < 0 || (ins->call_target[0] != '#') || bind_len >= 64u) {
                    snprintf(err, err_size, "invalid FB7 CALL target or result name in %s: %s",
                             b->label, ins->text);
                    goto done;
                }
                if (4u + bind_len + 1u > UINT8_MAX) {
                    snprintf(err, err_size, "FB7 CALL payload exceeds the legacy VM limit");
                    goto done;
                }
                out->opcode = FB7_OP_CALL;
                out->operand_count = 2;
                target_op = &operands[operand_count++];
                target_op->kind = FB7_OPERAND_BLOCK;
                target_op->value = fgir_to_code[target];
                bind_op = &operands[operand_count++];
                bind_op->kind = FB7_OPERAND_CONST;
                bind_op->value = constant_count;
                bind_k = &constants[constant_count];
                bind_k->kind = FB7_CONST_UTF8;
                bind_k->length = (uint32_t)bind_len;
                if (bind_len) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(bind_len);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], ins->call_out, bind_len);
                    bind_k->data = owned_const_data[constant_count];
                } else bind_k->data = (const uint8_t *)"";
                constant_count++;
            } else if (ins->kind == FGIR_CALL_BLOCK) {
                char target_expr[FGIR_MAX_LABEL];
                char bind_name[64];
                size_t target_len, bind_len, total;
                uint8_t call_block_payload[FGIR_MAX_LABEL + 64u];
                int cb_rc = flat_fb_dense_lower_call_block(prog, b, ins, target_expr,
                                                            sizeof target_expr, bind_name,
                                                            sizeof bind_name);
                FlatFbV7CodeOperand *payload_op;
                FlatFbV7CodeConstant *payload_k;
                if (cb_rc < 0) {
                    snprintf(err, err_size, "invalid structured dense call-block operands");
                    goto done;
                }
                if (cb_rc == 0) {
                    snprintf(target_expr, sizeof target_expr, "%s", ins->call_target);
                    snprintf(bind_name, sizeof bind_name, "%s", ins->call_out);
                }
                target_len = strlen(target_expr) + 1u;
                bind_len = strlen(bind_name) + 1u;
                total = target_len + bind_len;
                if (!target_expr[0] || total > sizeof call_block_payload || total > UINT8_MAX) {
                    snprintf(err, err_size, "call block expression too long");
                    goto done;
                }
                memcpy(call_block_payload, target_expr, target_len);
                memcpy(call_block_payload + target_len, bind_name, bind_len);
                out->opcode = FB7_OP_CALL_BLOCK;
                out->operand_count = 1;
                payload_op = &operands[operand_count++];
                payload_op->kind = FB7_OPERAND_CONST;
                payload_op->value = constant_count;
                payload_k = &constants[constant_count];
                payload_k->kind = FB7_CONST_BYTES;
                payload_k->length = (uint32_t)total;
                owned_const_data[constant_count] = (uint8_t *)malloc(total);
                if (!owned_const_data[constant_count]) {
                    snprintf(err, err_size, "out of memory");
                    goto done;
                }
                memcpy(owned_const_data[constant_count], call_block_payload, total);
                payload_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_FUNC_CALL_VM) {
                const FgirFunction *fn = NULL;
                uint8_t call_payload[255];
                size_t pos = 0;
                uint16_t fi;
                uint8_t argc = 0;
                int pi;
                FlatFbV7CodeOperand *payload_op;
                FlatFbV7CodeConstant *payload_k;

                if (ins->func_resolved_index >= 0) {
                    fn = flat_func_at(prog, ins->func_resolved_index);
                } else if (!ins->func_call_dynamic_tag) {
                    fn = flat_func_find(prog, ins->func_name);
                }
                if (ins->func_call_dynamic_tag) {
                    char argbuf[FGIR_MAX_LINE];
                    char argtok[FGIR_MAX_FUNC_PARAMS][64];
                    int ac = 0;
                    snprintf(argbuf, sizeof argbuf, "%s", ins->func_args);
                    if (flat_func_split_param_list(argbuf, argtok, FGIR_MAX_FUNC_PARAMS, &ac) != 0) {
                        snprintf(err, err_size, "call vm: too many arguments");
                        goto done;
                    }
                    argc = (uint8_t)ac;
                    for (pi = 0; pi < prog->function_count; pi++) {
                        if (strcmp(prog->functions[pi].name, ins->func_name) == 0 &&
                            prog->functions[pi].param_count == (int)argc) {
                            fn = &prog->functions[pi];
                            break;
                        }
                    }
                    fi = (uint16_t)FLAT_FUNC_CALL_FI_DYNAMIC;
                } else {
                    if (!fn) {
                        snprintf(err, err_size, "call vm: unknown function %s", ins->func_name);
                        goto done;
                    }
                    fi = (uint16_t)(ins->func_resolved_index >= 0 ? ins->func_resolved_index
                                                                 : flat_func_index(prog, ins->func_name));
                    argc = (uint8_t)fn->param_count;
                }
                if (!fn || (fi != FLAT_FUNC_CALL_FI_DYNAMIC && fi >= (uint16_t)prog->function_count)) {
                    snprintf(err, err_size, "call vm: invalid function reference %s", ins->func_name);
                    goto done;
                }
                memcpy(call_payload + pos, &fi, 2u); pos += 2u;
                call_payload[pos++] = argc;
                call_payload[pos++] = (uint8_t)(fn->is_global_executor ? 1u : 0u);
                if (fi == FLAT_FUNC_CALL_FI_DYNAMIC) {
                    size_t nl = strlen(ins->func_name) + 1u;
                    size_t tl = strlen(ins->func_call_tag_expr) + 1u;
                    if (pos + nl + tl > sizeof call_payload) {
                        snprintf(err, err_size, "call vm payload too long");
                        goto done;
                    }
                    memcpy(call_payload + pos, ins->func_name, nl); pos += nl;
                    memcpy(call_payload + pos, ins->func_call_tag_expr, tl); pos += tl;
                }
                for (pi = 0; pi < fn->return_count; pi++) {
                    const char *ret_name = (pi < ins->func_ret_count) ? ins->func_rets[pi]
                                                                      : fn->return_names[pi];
                    size_t n = strlen(ret_name) + 1u;
                    if (!ret_name[0] || pos + n > sizeof call_payload) {
                        snprintf(err, err_size, "call vm: invalid or oversized return binding");
                        goto done;
                    }
                    memcpy(call_payload + pos, ret_name, n); pos += n;
                }
                for (pi = 0; pi < fn->param_count; pi++) {
                    size_t n = strlen(fn->params[pi]) + 1u;
                    if (pos + n > sizeof call_payload) {
                        snprintf(err, err_size, "call vm payload too long");
                        goto done;
                    }
                    memcpy(call_payload + pos, fn->params[pi], n); pos += n;
                }
                if (pos == 0 || pos > UINT8_MAX) {
                    snprintf(err, err_size, "call vm payload too long");
                    goto done;
                }
                out->opcode = FB7_OP_CALL_FUNCTION;
                out->operand_count = 1;
                payload_op = &operands[operand_count++];
                payload_op->kind = FB7_OPERAND_CONST;
                payload_op->value = constant_count;
                payload_k = &constants[constant_count];
                payload_k->kind = FB7_CONST_BYTES;
                payload_k->length = (uint32_t)pos;
                owned_const_data[constant_count] = (uint8_t *)malloc(pos);
                if (!owned_const_data[constant_count]) {
                    snprintf(err, err_size, "out of memory");
                    goto done;
                }
                memcpy(owned_const_data[constant_count], call_payload, pos);
                payload_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_JUMP) {
                int target = find_block_idx(prog, ins->call_target);
                FlatFbV7CodeOperand *target_op = &operands[operand_count++];
                if (target < 0 || !ins->call_target[0] || ins->call_target[0] != '#') {
                    snprintf(err, err_size, "invalid FB7 JUMP target in %s: %s", b->label, ins->call_target);
                    goto done;
                }
                out->opcode = FB7_OP_JUMP;
                out->operand_count = 1;
                target_op->kind = FB7_OPERAND_BLOCK;
                target_op->value = fgir_to_code[target];
            } else if (ins->kind == FGIR_RETURN) {
                out->opcode = FB7_OP_RETURN;
                out->operand_count = 0;
            } else if (ins->kind == FGIR_NEXT) {
                out->opcode = FB7_OP_NEXT;
                out->operand_count = 0;
            } else if (ins->kind == FGIR_FOREACH) {
                int target = loop_block_compile_idx(prog, ins->foreach_block);
                size_t n = strlen(text);
                FlatFbV7CodeOperand *target_op = &operands[operand_count++];
                FlatFbV7CodeOperand *line_op = &operands[operand_count++];
                FlatFbV7CodeConstant *line_k = &constants[constant_count];
                if (target < 0 || !ins->foreach_item[0] || !ins->foreach_block[0] ||
                    n == 0 || n + 1u + 4u > UINT8_MAX) {
                    snprintf(err, err_size, "invalid or oversized FB7 FOREACH in %s: %s", b->label, text);
                    goto done;
                }
                out->opcode = FB7_OP_FOREACH;
                out->operand_count = 2;
                target_op->kind = FB7_OPERAND_BLOCK;
                target_op->value = fgir_to_code[target];
                line_op->kind = FB7_OPERAND_CONST;
                line_op->value = constant_count;
                line_k->kind = FB7_CONST_UTF8;
                line_k->length = (uint32_t)n;
                if (dense_rc > 0) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(n);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], text, n);
                    line_k->data = owned_const_data[constant_count];
                } else line_k->data = (const uint8_t *)text;
                constant_count++;
            } else if (ins->kind == FGIR_FOR) {
                int target = loop_block_compile_idx(prog, ins->foreach_block);
                size_t n = strlen(text);
                FlatFbV7CodeOperand *target_op = &operands[operand_count++];
                FlatFbV7CodeOperand *line_op = &operands[operand_count++];
                FlatFbV7CodeConstant *line_k = &constants[constant_count];
                /* A non-literal third argument (for example a STRING variable)
                 * is resolved by the existing FLVM setup_for() at runtime.
                 * FB7 still needs a valid BLOCK operand for its container; use
                 * block zero as the legacy-compatible fallback payload. The
                 * original source line is preserved and setup_for() replaces
                 * this fallback with the dynamically resolved target. */
                if (target < 0) {
                    target = 0;
                }
                if (prog->block_count == 0 || !ins->for_limit[0] || !ins->foreach_item[0] ||
                    !ins->foreach_block[0] || n == 0 || n + 1u + 4u > UINT8_MAX) {
                    snprintf(err, err_size, "invalid or oversized FB7 FOR in %s: %s", b->label, text);
                    goto done;
                }
                if (flat_number_is_negative_literal_token(ins->for_limit)) {
                    snprintf(err, err_size, "for: negative ntimes literal: %s", text);
                    goto done;
                }
                out->opcode = FB7_OP_FOR;
                out->operand_count = 2;
                target_op->kind = FB7_OPERAND_BLOCK;
                target_op->value = fgir_to_code[target];
                line_op->kind = FB7_OPERAND_CONST;
                line_op->value = constant_count;
                line_k->kind = FB7_CONST_UTF8;
                line_k->length = (uint32_t)n;
                if (dense_rc > 0) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(n);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], text, n);
                    line_k->data = owned_const_data[constant_count];
                } else line_k->data = (const uint8_t *)text;
                constant_count++;
            } else if (ins->kind == FGIR_WHILE || ins->kind == FGIR_DOWHILE) {
                int target = loop_block_compile_idx(prog, ins->foreach_block);
                size_t n = strlen(ins->loop_cond);
                FlatFbV7CodeOperand *target_op = &operands[operand_count++];
                FlatFbV7CodeOperand *cond_op = &operands[operand_count++];
                FlatFbV7CodeOperand *var_op = &operands[operand_count++];
                FlatFbV7CodeConstant *cond_k = &constants[constant_count];
                if (target < 0 || !ins->foreach_block[0] || n == 0 || n + 6u > UINT8_MAX) {
                    snprintf(err, err_size, "invalid or oversized FB7 WHILE/DOWHILE in %s: %s", b->label, text);
                    goto done;
                }
                out->opcode = ins->kind == FGIR_WHILE ? FB7_OP_WHILE : FB7_OP_DOWHILE;
                out->operand_count = 3;
                target_op->kind = FB7_OPERAND_BLOCK; target_op->value = fgir_to_code[target];
                cond_op->kind = FB7_OPERAND_CONST; cond_op->value = constant_count;
                var_op->kind = FB7_OPERAND_I64; var_op->value = ins->loop_cond_is_var ? 1u : 0u;
                cond_k->kind = FB7_CONST_UTF8; cond_k->length = (uint32_t)n;
                owned_const_data[constant_count] = (uint8_t *)malloc(n);
                if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                memcpy(owned_const_data[constant_count], ins->loop_cond, n);
                cond_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_LOOP) {
                int target = loop_block_compile_idx(prog, ins->foreach_block);
                FlatFbV7CodeOperand *target_op = &operands[operand_count++];
                if (target < 0 || !ins->foreach_block[0]) {
                    snprintf(err, err_size, "invalid FB7 LOOP in %s: %s", b->label, text); goto done;
                }
                out->opcode = FB7_OP_LOOP; out->operand_count = 1;
                target_op->kind = FB7_OPERAND_BLOCK; target_op->value = fgir_to_code[target];
            } else if (ins->kind == FGIR_FREE) {
                char var[64];
                size_t n;
                FlatFbV7CodeOperand *name_op = &operands[operand_count++];
                FlatFbV7CodeConstant *name_k = &constants[constant_count];
                if (flat_parse_free_varname(text, var, sizeof var) != 0) {
                    snprintf(err, err_size, "invalid FB7 FREE: %s", text);
                    goto done;
                }
                n = strlen(var);
                out->opcode = FB7_OP_FREE;
                out->operand_count = 1;
                name_op->kind = FB7_OPERAND_CONST;
                name_op->value = constant_count;
                name_k->kind = FB7_CONST_UTF8;
                name_k->length = (uint32_t)n;
                owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                if (n) memcpy(owned_const_data[constant_count], var, n);
                name_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_FREEZE) {
                char var[64];
                size_t n;
                FlatFbV7CodeOperand *name_op = &operands[operand_count++];
                FlatFbV7CodeConstant *name_k = &constants[constant_count];
                if (flat_parse_freeze_varname(text, var, sizeof var) != 0) {
                    snprintf(err, err_size, "invalid FB7 FREEZE: %s", text); goto done;
                }
                n = strlen(var);
                out->opcode = FB7_OP_FREEZE;
                out->operand_count = 1;
                name_op->kind = FB7_OPERAND_CONST;
                name_op->value = constant_count;
                name_k->kind = FB7_CONST_UTF8;
                name_k->length = (uint32_t)n;
                owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                if (n) memcpy(owned_const_data[constant_count], var, n);
                name_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_RAISE_PANIC) {
                int handler = find_panic_handler(prog, b, ins);
                FlatFbV7CodeOperand *handler_op = NULL;
                out->opcode = FB7_OP_PANIC;
                out->operand_count = 0;
                if (handler >= 0) {
                    handler_op = &operands[operand_count++];
                    handler_op->kind = FB7_OPERAND_BLOCK;
                    handler_op->value = fgir_to_code[handler];
                    out->operand_count = 1;
                }
            } else if (ins->kind == FGIR_PANIC_RESET) {
                out->opcode = FB7_OP_PANIC_RESET;
                out->operand_count = 0;
            } else if (ins->kind == FGIR_PANIC_REASON || ins->kind == FGIR_PANIC_LOC) {
                char var[64];
                size_t n;
                FlatFbV7CodeOperand *name_op = &operands[operand_count++];
                FlatFbV7CodeConstant *name_k = &constants[constant_count];
                int parse_rc = ins->kind == FGIR_PANIC_REASON
                    ? flat_parse_panic_reason_bind(text, var, sizeof var)
                    : flat_parse_panic_loc_bind(text, var, sizeof var);
                if (parse_rc != 0) {
                    snprintf(err, err_size, "invalid FB7 panic state binding: %s", text); goto done;
                }
                n = strlen(var);
                out->opcode = ins->kind == FGIR_PANIC_REASON ? FB7_OP_PANIC_REASON : FB7_OP_PANIC_LOC;
                out->operand_count = 1;
                name_op->kind = FB7_OPERAND_CONST;
                name_op->value = constant_count;
                name_k->kind = FB7_CONST_UTF8;
                name_k->length = (uint32_t)n;
                owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                if (n) memcpy(owned_const_data[constant_count], var, n);
                name_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_ASSIGN) {
                FlatFbV7CodeConstant *k = &constants[constant_count];
                FlatFbV7CodeOperand *line_op = &operands[operand_count++];
                FlatFbV7CodeOperand *mod_op = &operands[operand_count++];
                char chk[FGIR_MAX_LINE];
                char *lhs, *rhs;
                FlatAssignSplitForm form;
                int is_const = 0;
                size_t n = strlen(text);
                int handler = -1;
                if (n + 1u + 1u + (ins->line_mod == FGIR_LINE_MOD_TILDE ? 4u : 0u) > 225u) {
                    snprintf(err, err_size, "FB7-v21 ASSIGN exceeds the existing VM OP_ASSIGN payload limit");
                    goto done;
                }
                snprintf(chk, sizeof chk, "%s", text);
                if (flat_assign_strip_const_prefix(chk, &is_const) != 0 ||
                    (is_const && !flat_assign_lhs_has_type_in_bind(chk)) ||
                    flat_assign_split_line(chk, &lhs, &rhs, &form) != 0 ||
                    flat_bind_validate_lhs(lhs, schemas, err, err_size) != 0) {
                    if (!err[0]) snprintf(err, err_size, is_const && !flat_assign_lhs_has_type_in_bind(chk)
                                              ? "const bind requires :type: %s" : "invalid assignment: %s", text);
                    goto done;
                }
                (void)rhs; (void)form;
                if (ins->line_mod != FGIR_LINE_MOD_NONE && ins->line_mod != FGIR_LINE_MOD_Q &&
                    ins->line_mod != FGIR_LINE_MOD_TILDE) {
                    snprintf(err, err_size, "unsupported ASSIGN line modifier in FB7-v21");
                    goto done;
                }
                out->opcode = FB7_OP_ASSIGN;
                out->operand_count = 2;
                line_op->kind = FB7_OPERAND_CONST;
                line_op->value = constant_count;
                mod_op->kind = FB7_OPERAND_I64;
                mod_op->value = (uint64_t)(int64_t)ins->line_mod;
                k->kind = FB7_CONST_UTF8; k->length = (uint32_t)n;
                if (dense_rc > 0) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], text, n);
                    k->data = owned_const_data[constant_count];
                } else k->data = (const uint8_t *)text;
                constant_count++;
                if (ins->line_mod == FGIR_LINE_MOD_TILDE) {
                    handler = find_guard_handler(prog, b, ins);
                    if (handler >= 0) {
                        FlatFbV7CodeOperand *hop = &operands[operand_count++];
                        hop->kind = FB7_OPERAND_BLOCK;
                        hop->value = fgir_to_code[handler];
                        out->operand_count++;
                    }
                }
            } else if (ins->kind == FGIR_GUARD) {
                size_t n = strlen(text);
                int handler = find_guard_handler(prog, b, ins);
                FlatFbV7CodeOperand *op = &operands[operand_count++];
                FlatFbV7CodeConstant *k = &constants[constant_count];
                if (!n || n + 5u > UINT8_MAX) {
                    snprintf(err, err_size, "FB7-v21 GUARD expression is empty or exceeds the legacy VM payload limit");
                    goto done;
                }
                out->opcode = FB7_OP_GUARD;
                out->operand_count = 1;
                op->kind = FB7_OPERAND_EXPR; op->value = constant_count;
                k->kind = FB7_CONST_UTF8; k->length = (uint32_t)n;
                if (dense_rc > 0) {
                    owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                    if (!owned_const_data[constant_count]) { snprintf(err, err_size, "out of memory"); goto done; }
                    memcpy(owned_const_data[constant_count], text, n);
                    k->data = owned_const_data[constant_count];
                } else k->data = (const uint8_t *)text;
                constant_count++;
                if (handler >= 0) {
                    FlatFbV7CodeOperand *hop = &operands[operand_count++];
                    hop->kind = FB7_OPERAND_BLOCK; hop->value = fgir_to_code[handler];
                    out->operand_count++;
                }
            } else if (ins->kind == FGIR_LIST_PATH_DELETE) {
                size_t n = strlen(text);
                FlatFbV7CodeOperand *path_op = &operands[operand_count++];
                FlatFbV7CodeConstant *path_k = &constants[constant_count];
                if (n == 0 || n >= 384u) {
                    snprintf(err, err_size, "invalid or oversized list path delete: %s", text);
                    goto done;
                }
                out->opcode = FB7_OP_LIST_PATH_DELETE;
                out->operand_count = 1;
                path_op->kind = FB7_OPERAND_CONST;
                path_op->value = constant_count;
                path_k->kind = FB7_CONST_UTF8;
                path_k->length = (uint32_t)n;
                owned_const_data[constant_count] = (uint8_t *)malloc(n ? n : 1u);
                if (!owned_const_data[constant_count]) {
                    snprintf(err, err_size, "out of memory");
                    goto done;
                }
                memcpy(owned_const_data[constant_count], text, n);
                path_k->data = owned_const_data[constant_count];
                constant_count++;
            } else if (ins->kind == FGIR_OK || ins->kind == FGIR_FAIL) {
                out->opcode = ins->kind == FGIR_OK ? FB7_OP_OK : FB7_OP_FAIL;
                out->operand_count = 0;
            } else {
                snprintf(err, err_size,
                         "FB7 executable does not support instruction %d in block %s",
                         ins->kind, b->label);
                goto done;
            }
            instr_legacy_ips[instruction_count] = legacy_ip;
            if (out->opcode == FB7_OP_CALL) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 4u + strlen(ins->call_out) + 1u;
            } else if (out->opcode == FB7_OP_JUMP) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 4u;
            } else if (out->opcode == FB7_OP_CALL_BLOCK || out->opcode == FB7_OP_CALL_FUNCTION) {
                const FlatFbV7CodeOperand *payload_op = &operands[out->first_operand];
                const FlatFbV7CodeConstant *payload_k = &constants[payload_op->value];
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + payload_k->length;
            } else if (out->opcode == FB7_OP_NATIVE) {
                char native_line[FGIR_MAX_LINE], inner[FGIR_MAX_LINE], nerr[256];
                char *arrow;
                uint16_t native_id;
                const char *bind = ins->call_out;
                snprintf(native_line, sizeof native_line, "%s", text);
                if (ins->dense_op == FGIR_DENSE_OP_NA && (arrow = strstr(native_line, " -> ")) != NULL) {
                    *arrow = '\0'; bind = arrow + 4;
                }
                if (flat_native_split_call_prog(native_line, prog, b->native_unit_index,
                                                &native_id, inner, sizeof inner, nerr, sizeof nerr) != 0) {
                    snprintf(err, err_size, "%s", nerr[0] ? nerr : "invalid native call"); goto done;
                }
                (void)native_id;
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 2u + strlen(inner) + 1u + strlen(bind) + 1u + 1u + 4u;
            } else if (out->opcode == FB7_OP_ASSIGN) {
                size_t n = strlen(text);
                size_t psz = 2u + n + (ins->line_mod == FGIR_LINE_MOD_TILDE ? 4u : 0u);
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + psz;
            } else if (out->opcode == FB7_OP_GUARD) {
                size_t n = strlen(text);
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 5u + n;
            } else if (out->opcode == FB7_OP_FOREACH || out->opcode == FB7_OP_FOR) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 4u + strlen(text) + 1u;
            } else if (out->opcode == FB7_OP_WHILE || out->opcode == FB7_OP_DOWHILE) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 5u + strlen(ins->loop_cond) + 1u;
            } else if (out->opcode == FB7_OP_LOOP) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 4u;
            } else if (out->opcode == FB7_OP_PANIC) {
                flat_panic_loc_fmt(b, ins, panic_locs[instruction_count], sizeof(panic_locs[instruction_count]));
                if (panic_locs[instruction_count][0]) panic_site_count++;
                legacy_ip += 2u + 4u;
            } else if (out->opcode == FB7_OP_PANIC_REASON || out->opcode == FB7_OP_PANIC_LOC) {
                const FlatFbV7CodeOperand *name_op = &operands[out->first_operand];
                const FlatFbV7CodeConstant *name_k = &constants[name_op->value];
                legacy_ip += 2u + name_k->length + 1u;
            } else if (out->opcode == FB7_OP_FREE || out->opcode == FB7_OP_FREEZE) {
                char var[64];
                int parse_rc = out->opcode == FB7_OP_FREE
                    ? flat_parse_free_varname(text, var, sizeof var)
                    : flat_parse_freeze_varname(text, var, sizeof var);
                if (parse_rc != 0) {
                    snprintf(err, err_size, "invalid FB7 %s: %s",
                             out->opcode == FB7_OP_FREE ? "FREE" : "FREEZE", text); goto done;
                }
                legacy_ip += 2u + strlen(var) + 1u;
            } else if (out->opcode == FB7_OP_LIST_PATH_DELETE) {
                const FlatFbV7CodeOperand *path_op = &operands[out->first_operand];
                const FlatFbV7CodeConstant *path_k = &constants[path_op->value];
                legacy_ip += 2u + path_k->length + 1u;
            } else {
                legacy_ip += 2u;
            }
            if (legacy_ip > UINT32_MAX) { snprintf(err, err_size, "FB7-v21 bytecode offset exceeds 32-bit range"); goto done; }
            instruction_count++;
        }
        if (bi == 0 && prog->block_count > 1 && !fgir_block_ends_control(b)) {
            FlatFbV7CodeInstruction *out = &instructions[instruction_count];
            out->opcode = FB7_OP_OK;
            out->first_operand = operand_count;
            out->operand_count = 0;
            out->source_line = 0;
            instr_legacy_ips[instruction_count] = legacy_ip;
            legacy_ip += 2u;
            instruction_count++;
        }
        blocks[bi].block_id = (uint32_t)bi;
        blocks[bi].first_instruction = block_first;
        blocks[bi].instruction_count = (uint32_t)(b->instr_count +
            ((bi == 0 && prog->block_count > 1 && !fgir_block_ends_control(b)) ? 1 : 0));
    }

    memset(&code, 0, sizeof code);
    code.block_count = (uint32_t)prog->block_count;
    code.instruction_count = instruction_count;
    code.operand_count = operand_count;
    code.constant_count = constant_count;
    code.blocks = blocks;
    code.instructions = instructions;
    code.operands = operand_count ? operands : NULL;
    code.constants = constant_count ? constants : NULL;
    if (flat_fb_v7_encode_code(&code, &payload, &payload_len) != 0) {
        snprintf(err, err_size, "unable to encode FB7 CODE v1 executable instructions");
        goto done;
    }
    if (flat_fb7_build_natv(native_symbols, native_symbol_count, &natv_data, &natv_len,
                            err, err_size) != 0) goto done;
    if (schemas && schemas->count > 0) {
        FILE *sf = tmpfile();
        long sz;
        if (!sf || flat_fb_write_schm_section(sf, schemas, FLAT_FB_V7_FORMAT_VERSION) != 0 ||
            (sz = ftell(sf)) < 0 || fseek(sf, 0, SEEK_SET) != 0) {
            if (sf) fclose(sf);
            snprintf(err, err_size, "failed to build FB7 SCHM section");
            goto done;
        }
        schm_len = (size_t)sz;
        schm_data = (uint8_t *)malloc(schm_len ? schm_len : 1u);
        if (!schm_data || fread(schm_data, 1, schm_len, sf) != schm_len) {
            fclose(sf);
            snprintf(err, err_size, "failed to read FB7 SCHM section");
            goto done;
        }
        fclose(sf);
    }

    for (bi = 0; bi < prog->block_count; ++bi) {
        size_t n = strlen(labels[bi]);
        if (n == 0 || n >= FGIR_MAX_LABEL || label_len > SIZE_MAX - n - 2u) {
            snprintf(err, err_size, "invalid FB7 block label");
            goto done;
        }
        label_len += n + 2u;
    }
    label_data = (uint8_t *)calloc(label_len, 1u);
    if (!label_data) { snprintf(err, err_size, "out of memory"); goto done; }
    label_data[0] = (uint8_t)(FLAT_FB_LABEL_MAGIC & 0xffu);
    label_data[1] = (uint8_t)((FLAT_FB_LABEL_MAGIC >> 8) & 0xffu);
    label_data[2] = (uint8_t)((FLAT_FB_LABEL_MAGIC >> 16) & 0xffu);
    label_data[3] = (uint8_t)((FLAT_FB_LABEL_MAGIC >> 24) & 0xffu);
    label_data[4] = (uint8_t)(prog->block_count & 0xffu);
    label_data[5] = (uint8_t)((prog->block_count >> 8) & 0xffu);
    {
        size_t pos = 6u;
        for (bi = 0; bi < prog->block_count; ++bi) {
            size_t n = strlen(labels[bi]);
            label_data[pos++] = (uint8_t)(n & 0xffu);
            label_data[pos++] = (uint8_t)((n >> 8) & 0xffu);
            memcpy(label_data + pos, labels[bi], n); pos += n;
        }
    }
    if (panic_site_count) {
        uint32_t pi = 0;
        for (i = 0; i < (int)instruction_count; ++i) {
            if (panic_locs[i][0]) {
                size_t n = strlen(panic_locs[i]);
                if (n >= FLAT_PANIC_LOC_MAX || plin_len > SIZE_MAX - n - 6u) {
                    snprintf(err, err_size, "invalid FB7 panic location"); goto done;
                }
                plin_len += n + 6u;
                pi++;
            }
        }
        if (pi != panic_site_count) { snprintf(err, err_size, "internal FB7 panic-site count mismatch"); goto done; }
        plin_data = (uint8_t *)calloc(plin_len, 1u);
        if (!plin_data) { snprintf(err, err_size, "out of memory"); goto done; }
        plin_data[0] = (uint8_t)(FLAT_FB_PLIN_MAGIC & 0xffu);
        plin_data[1] = (uint8_t)((FLAT_FB_PLIN_MAGIC >> 8) & 0xffu);
        plin_data[2] = (uint8_t)((FLAT_FB_PLIN_MAGIC >> 16) & 0xffu);
        plin_data[3] = (uint8_t)((FLAT_FB_PLIN_MAGIC >> 24) & 0xffu);
        plin_data[4] = (uint8_t)(panic_site_count & 0xffu);
        plin_data[5] = (uint8_t)((panic_site_count >> 8) & 0xffu);
        plin_data[6] = (uint8_t)((panic_site_count >> 16) & 0xffu);
        plin_data[7] = (uint8_t)((panic_site_count >> 24) & 0xffu);
        {
            size_t pos = 8u;
            for (i = 0; i < (int)instruction_count; ++i) {
                if (panic_locs[i][0]) {
                    size_t n = strlen(panic_locs[i]);
                    uint32_t ip32 = (uint32_t)instr_legacy_ips[i];
                    plin_data[pos++] = (uint8_t)(ip32 & 0xffu);
                    plin_data[pos++] = (uint8_t)((ip32 >> 8) & 0xffu);
                    plin_data[pos++] = (uint8_t)((ip32 >> 16) & 0xffu);
                    plin_data[pos++] = (uint8_t)((ip32 >> 24) & 0xffu);
                    plin_data[pos++] = (uint8_t)(n & 0xffu);
                    plin_data[pos++] = (uint8_t)((n >> 8) & 0xffu);
                    memcpy(plin_data + pos, panic_locs[i], n); pos += n;
                }
            }
        }
    }
    bpar = (FlatFbBlockParams *)calloc((size_t)prog->block_count, sizeof *bpar);
    if (!bpar) {
        snprintf(err, err_size, "out of memory");
        goto done;
    }
    for (bi = 0; bi < prog->block_count; ++bi) {
        const FgirBlock *b = ordered[bi];
        int pj;
        bpar[bi].param_count = (uint8_t)b->param_count;
        for (pj = 0; pj < b->param_count; ++pj) {
            snprintf(bpar[bi].params[pj], sizeof bpar[bi].params[pj], "%s", b->params[pj]);
        }
    }
    bpar_len = flat_fb_block_params_section_size((uint16_t)prog->block_count, bpar);
    if (bpar_len > 0) {
        FILE *bf = tmpfile();
        long bsz;
        if (!bf || flat_fb_write_block_params_section(bf, (uint16_t)prog->block_count, bpar) != 0 ||
            (bsz = ftell(bf)) < 0 || fseek(bf, 0, SEEK_SET) != 0) {
            if (bf) fclose(bf);
            snprintf(err, err_size, "failed to build FB7 BPAR section");
            goto done;
        }
        bpar_len = (size_t)bsz;
        bpar_data = (uint8_t *)malloc(bpar_len ? bpar_len : 1u);
        if (!bpar_data || fread(bpar_data, 1, bpar_len, bf) != bpar_len) {
            fclose(bf);
            snprintf(err, err_size, "failed to read FB7 BPAR section");
            goto done;
        }
        fclose(bf);
    }

    jbmx_len = flat_fb_jbmx_section_size((uint16_t)prog->block_count);
    jbmx_limits = (uint32_t *)calloc((size_t)prog->block_count, sizeof *jbmx_limits);
    jbmx_data = (uint8_t *)malloc(jbmx_len ? jbmx_len : 1u);
    if ((!jbmx_limits && prog->block_count > 0) || !jbmx_data) {
        snprintf(err, err_size, "out of memory");
        goto done;
    }
    for (bi = 0; bi < prog->block_count; ++bi) {
        const FgirBlock *b = ordered[bi];
        if (b->jump_block_max_override >= 0) {
            jbmx_limits[bi] = (uint32_t)b->jump_block_max_override;
        } else {
            jbmx_limits[bi] = prog->jump_block_max_global;
        }
    }
    {
        FILE *jf = tmpfile();
        long jsz;
        if (!jf || flat_fb_write_jbmx_section(jf, (uint16_t)prog->block_count, jbmx_limits) != 0 ||
            (jsz = ftell(jf)) < 0 || fseek(jf, 0, SEEK_SET) != 0) {
            if (jf) fclose(jf);
            snprintf(err, err_size, "failed to build FB7 JBMX section");
            goto done;
        }
        jbmx_len = (size_t)jsz;
        if (fread(jbmx_data, 1, jbmx_len, jf) != jbmx_len) {
            fclose(jf);
            snprintf(err, err_size, "failed to read FB7 JBMX section");
            goto done;
        }
        fclose(jf);
    }
    if (prog->runtime_limits_mask) {
        plmt_len = flat_fb_plmt_section_size();
        plmt_data = (uint8_t *)malloc(plmt_len);
        if (!plmt_data ||
            flat_fb_write_plmt_section(plmt_data, plmt_len, &prog->runtime_limits,
                                       prog->runtime_limits_mask) != 0) {
            snprintf(err, err_size, "failed to build FB7 PLMT section");
            goto done;
        }
    }

    memset(sections, 0, sizeof sections);
    memcpy(sections[0].id, "BLBL", 4);
    sections[0].flags = 0;
    sections[0].data = label_data;
    sections[0].length = label_len;
    memcpy(sections[1].id, "CODE", 4);
    sections[1].flags = FLAT_FB_V7_SECTION_REQUIRED;
    sections[1].data = payload;
    sections[1].length = payload_len;
    {
        int si = 2;
        if (bpar_data) {
            memcpy(sections[si].id, "BPAR", 4);
            sections[si].flags = 0;
            sections[si].data = bpar_data;
            sections[si].length = bpar_len;
            si++;
        }
        if (jbmx_data) {
            memcpy(sections[si].id, "JBMX", 4);
            sections[si].flags = 0;
            sections[si].data = jbmx_data;
            sections[si].length = jbmx_len;
            si++;
        }
        if (schm_data) {
            memcpy(sections[si].id, "SCHM", 4);
            sections[si].flags = 0;
            sections[si].data = schm_data;
            sections[si].length = schm_len;
            si++;
        }
        if (fnat_data) {
            memcpy(sections[si].id, "FNAT", 4);
            sections[si].flags = 0;
            sections[si].data = fnat_data;
            sections[si].length = fnat_len;
            si++;
        }
        if (fnun_data) {
            memcpy(sections[si].id, "FNUN", 4);
            sections[si].flags = 0;
            sections[si].data = fnun_data;
            sections[si].length = fnun_len;
            si++;
        }
        if (ffun_data) {
            memcpy(sections[si].id, "FFUN", 4);
            sections[si].flags = 0;
            sections[si].data = ffun_data;
            sections[si].length = ffun_len;
            si++;
        }
        if (natv_data) {
            memcpy(sections[si].id, "NATV", 4);
            sections[si].flags = 0;
            sections[si].data = natv_data;
            sections[si].length = natv_len;
            si++;
        }
        if (panic_site_count) {
            memcpy(sections[si].id, "PLIN", 4);
            sections[si].flags = 0;
            sections[si].data = plin_data;
            sections[si].length = plin_len;
            si++;
        }
        if (plmt_data) {
            memcpy(sections[si].id, "PLMT", 4);
            sections[si].flags = 0;
            sections[si].data = plmt_data;
            sections[si].length = plmt_len;
            si++;
        }
    }
    f = fopen(out_path, "wb");
    if (!f) { snprintf(err, err_size, "unable to open output file '%s'", out_path); goto done; }
    if (flat_fb_v7_write_container(f, (uint16_t)prog->block_count, var_slots, sections,
                                   (uint16_t)(2 + (bpar_data ? 1 : 0) + (jbmx_data ? 1 : 0) +
                                              (schm_data ? 1 : 0) + (fnat_data ? 1 : 0) +
                                              (fnun_data ? 1 : 0) + (ffun_data ? 1 : 0) +
                                              (natv_data ? 1 : 0) + (panic_site_count ? 1 : 0) +
                                              (plmt_data ? 1 : 0))) != 0 || ferror(f)) {
        snprintf(err, err_size, "unable to write FB7 output '%s'", out_path); goto done;
    }
    rc = 0;

done:
    if (f && fclose(f) != 0 && rc == 0) { snprintf(err, err_size, "unable to close FB7 output file '%s'", out_path); rc = -1; }
    free(payload); free(label_data); free(plin_data); free(fnun_data); free(fnat_data); free(schm_data);
    free(ffun_data); free(bpar_data); free(jbmx_data); free(plmt_data); free(jbmx_limits); free(bpar);
    free(ordered); free(fgir_to_code); free(blocks);
    free(panic_locs); free(instr_legacy_ips);
    if (owned_const_data) {
        uint32_t ci;
        for (ci = 0; ci < instruction_count * 2u; ++ci) free(owned_const_data[ci]);
    }
    free(owned_const_data); free(instructions); free(operands); free(constants); free(labels);
    if (rc != 0) remove(out_path);
    return rc;
}

int flat_compile_fgir(const FgirProgram *prog, const char *out_path, char *err, size_t err_size) {
    BlockOff *offs = NULL;
    EmitBuf code = {0};
    uint32_t *block_ids = NULL;
    uint32_t var_slots = 0;
    size_t stream_base;
    FILE *f;
    int i;
    FlatSchemaCatalog schema_catalog;
    FlatCompileContext compile_ctx;
    int fb_version = 6;

    if (!prog || !out_path) {
        return -1;
    }
    if (flat_fb_version_from_env(&fb_version, err, err_size) != 0) {
        return -1;
    }
    memset(&schema_catalog, 0, sizeof schema_catalog);
    memset(&compile_ctx, 0, sizeof compile_ctx);
    if (flat_schema_build_catalog(prog->schemas, prog->schema_count, &schema_catalog, err,
                                  err_size) != 0) {
        return -1;
    }
    compile_ctx.schemas = &schema_catalog;
    if (fb_version == 7) {
        int v7_rc = flat_compile_fgir_v7_executable(prog, out_path, compile_ctx.schemas,
                                                   err, err_size);
        return v7_rc;
    }
    if (validate_free_in_program(prog, compile_ctx.schemas, err, err_size) != 0) {
        return -1;
    }
    if (validate_line_label_handlers(prog, err, err_size) != 0) {
        return -1;
    }
    if (validate_panic_handlers_no_return(prog, err, err_size) != 0) {
        return -1;
    }
    if (flat_native_use_validate_program(prog, err, err_size) != 0) {
        return -1;
    }
    if (flat_native_tag_validate_program(prog, err, err_size) != 0) {
        return -1;
    }
    if (flat_func_tag_validate_program(prog, err, err_size) != 0) {
        return -1;
    }
    if (flat_func_validate_program(prog, err, err_size) != 0) {
        return -1;
    }
    if (count_var_slots(prog, compile_ctx.schemas, &var_slots, err, err_size) != 0) {
        return -1;
    }

    offs = calloc((size_t)prog->block_count, sizeof(BlockOff));
    block_ids = calloc((size_t)prog->block_count, sizeof(uint32_t));
    if (!offs || !block_ids) {
        free(offs);
        free(block_ids);
        snprintf(err, err_size, "out of memory");
        return -1;
    }

    memset(&compile_ctx.panic_sites, 0, sizeof compile_ctx.panic_sites);
    stream_base = FLAT_FB_HEADER_SIZE_V13 + (size_t)prog->block_count * 8;
    {
        size_t cursor = stream_base;
        for (i = 0; i < prog->block_count; i++) {
            offs[i].abs_offset = cursor;
            block_ids[i] = (uint32_t)block_id_for(&prog->blocks[i]);
            cursor += measure_block(&compile_ctx, prog, i);
        }
    }

    for (i = 0; i < prog->block_count; i++) {
        if (emit_block_code(&compile_ctx, &code, prog, i, offs, stream_base,
                            &compile_ctx.panic_sites, err,
                            err_size) != 0) {
            free(offs);
            free(block_ids);
            free(compile_ctx.panic_sites.items);
            free(code.buf);
            return -1;
        }
    }

    f = fopen(out_path, "wb");
    if (!f) {
        snprintf(err, err_size, "cannot write %s", out_path);
        free(offs);
        free(block_ids);
        free(code.buf);
        return -1;
    }
    {
        const uint8_t magic[4] = { 'F', 'L', 'A', 'T' };
        const uint8_t sentinel = FLAT_FB_SENTINEL;
        const uint8_t version = FLAT_FB_FORMAT_VERSION;
        uint16_t count = (uint16_t)prog->block_count;
        uint32_t plin_off = (uint32_t)(stream_base + code.len);
        size_t plin_sz =
            flat_fb_plin_section_size((uint32_t)compile_ctx.panic_sites.count,
                                       compile_ctx.panic_sites.items);
        uint32_t labels_off = (uint32_t)(plin_off + plin_sz);
        uint32_t fnun_off = 0;
        uint32_t ffun_off = 0;
        uint32_t native_off = 0;
        uint32_t schm_off = 0;
        size_t label_sec = 6;
        size_t fnun_sz = 0;
        size_t ffun_sz = 0;
        size_t schm_sz = 0;
        size_t bpar_sz = 0;
        FlatFbBlockParams *bpar = NULL;
        uint32_t jbmx_off = 0;
        uint32_t *jbmx_limits = NULL;
        int li;

        for (li = 0; li < prog->block_count; li++) {
            label_sec += 2 + strlen(prog->blocks[li].label);
        }
        if (prog->native_unit_count > 0) {
            fnun_off = (uint32_t)(labels_off + label_sec);
        }
        if (fnun_off != 0) {
            FlatFbNativeUnit *units_tmp = NULL;

            units_tmp = calloc((size_t)prog->native_unit_count, sizeof(FlatFbNativeUnit));
            if (units_tmp) {
                int ui;
                for (ui = 0; ui < prog->native_unit_count; ui++) {
                    units_tmp[ui].decl_count = prog->native_units[ui].decl_count;
                    memcpy(units_tmp[ui].decls, prog->native_units[ui].decls,
                           sizeof(units_tmp[ui].decls));
                }
                fnun_sz = flat_fb_fnun_section_size(prog->native_unit_count, units_tmp, count);
                free(units_tmp);
            }
        }
        ffun_sz = flat_fb_ffun_section_size((uint16_t)prog->function_count, NULL);
        if (prog->function_count > 0) {
            FlatFbFunctionEntry *ftab = NULL;
            int fi;

            ftab = calloc((size_t)prog->function_count, sizeof(FlatFbFunctionEntry));
            if (ftab) {
                for (fi = 0; fi < prog->function_count; fi++) {
                    const FgirFunction *fn = &prog->functions[fi];
                    int bi;

                    int pj;
                    int rj;
                    snprintf(ftab[fi].name, sizeof ftab[fi].name, "%s", fn->name);
                    ftab[fi].return_count = (uint8_t)fn->return_count;
                    for (rj = 0; rj < fn->return_count; rj++) {
                        snprintf(ftab[fi].return_names[rj], sizeof ftab[fi].return_names[rj], "%s",
                                 fn->return_names[rj]);
                        ftab[fi].return_has_type_arr[rj] = fn->return_has_type_arr[rj];
                        snprintf(ftab[fi].return_type_spec_arr[rj],
                                 sizeof ftab[fi].return_type_spec_arr[rj], "%s",
                                 fn->return_type_spec_arr[rj]);
                    }
                    snprintf(ftab[fi].return_name, sizeof ftab[fi].return_name, "%s",
                             fn->return_name);
                    ftab[fi].param_count = (uint8_t)fn->param_count;
                    ftab[fi].func_vcx_slots = fn->func_vcx_slots;
                    ftab[fi].return_has_type = fn->return_has_type;
                    snprintf(ftab[fi].return_type_spec, sizeof ftab[fi].return_type_spec, "%s",
                             fn->return_type_spec);
                    for (pj = 0; pj < fn->param_count; pj++) {
                        ftab[fi].param_has_type[pj] = fn->param_has_type[pj];
                        snprintf(ftab[fi].param_type_spec[pj], sizeof ftab[fi].param_type_spec[pj],
                                 "%s", fn->param_type_spec[pj]);
                    }
                    ftab[fi].def_tag_has_section = fn->def_tag_has_section;
                    snprintf(ftab[fi].def_tag_canonical, sizeof ftab[fi].def_tag_canonical, "%s",
                             fn->def_tag_canonical);
                    for (bi = 0; bi < prog->block_count; bi++) {
                        if (strcmp(prog->blocks[bi].label, fn->impl_label) == 0) {
                            ftab[fi].impl_block_id = block_ids[bi];
                            break;
                        }
                    }
                    for (bi = 0; bi < prog->block_count; bi++) {
                        if (strcmp(prog->blocks[bi].label, fn->executor_label) == 0) {
                            ftab[fi].executor_block_id = block_ids[bi];
                            break;
                        }
                    }
                }
                ffun_sz = flat_fb_ffun_section_size((uint16_t)prog->function_count, ftab);
                free(ftab);
            }
        }
        if (fnun_off != 0) {
            ffun_off = (uint32_t)(fnun_off + fnun_sz);
        } else {
            ffun_off = (uint32_t)(labels_off + label_sec);
        }
        schm_sz = flat_fb_schm_section_size(&schema_catalog, FLAT_FB_FORMAT_VERSION);
        schm_off = 0;
        bpar = calloc((size_t)prog->block_count, sizeof *bpar);
        if (!bpar) {
            fclose(f);
            snprintf(err, err_size, "out of memory");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        for (li = 0; li < prog->block_count; li++) {
            int pj;
            bpar[li].param_count = (uint8_t)prog->blocks[li].param_count;
            for (pj = 0; pj < prog->blocks[li].param_count; pj++) {
                snprintf(bpar[li].params[pj], sizeof bpar[li].params[pj], "%s",
                         prog->blocks[li].params[pj]);
            }
        }
        bpar_sz = flat_fb_block_params_section_size(count, bpar);
        if (bpar_sz == 0) {
            free(bpar);
            fclose(f);
            snprintf(err, err_size, "invalid block parameter metadata");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        if (prog->optional_native_count > 0) {
            native_off = (uint32_t)(ffun_off + ffun_sz + schm_sz +
                                    flat_fb_jbmx_section_size(count) + bpar_sz);
        }
        fwrite(magic, 1, 4, f);
        fwrite(&sentinel, 1, 1, f);
        fwrite(&version, 1, 1, f);
        fwrite(&count, 1, 2, f);
        fwrite(&native_off, 1, 4, f);
        fwrite(&var_slots, 1, 4, f);
        fwrite(&labels_off, 1, 4, f);
        fwrite(&fnun_off, 1, 4, f);
        fwrite(&ffun_off, 1, 4, f);
        fwrite(&schm_off, 1, 4, f);
        {
            uint8_t jbmx_le[4];
            uint8_t plin_le[4];
            jbmx_le[0] = (uint8_t)(jbmx_off & 0xffu);
            jbmx_le[1] = (uint8_t)((jbmx_off >> 8) & 0xffu);
            jbmx_le[2] = (uint8_t)((jbmx_off >> 16) & 0xffu);
            jbmx_le[3] = (uint8_t)((jbmx_off >> 24) & 0xffu);
            plin_le[0] = (uint8_t)(plin_off & 0xffu);
            plin_le[1] = (uint8_t)((plin_off >> 8) & 0xffu);
            plin_le[2] = (uint8_t)((plin_off >> 16) & 0xffu);
            plin_le[3] = (uint8_t)((plin_off >> 24) & 0xffu);
            fwrite(jbmx_le, 1, 4, f);
            fwrite(plin_le, 1, 4, f);
        }
        jbmx_limits = calloc((size_t)prog->block_count, sizeof(uint32_t));
        if (!jbmx_limits && prog->block_count > 0) {
            fclose(f);
            snprintf(err, err_size, "out of memory");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        for (i = 0; i < prog->block_count; i++) {
            if (prog->blocks[i].jump_block_max_override >= 0) {
                jbmx_limits[i] = (uint32_t)prog->blocks[i].jump_block_max_override;
            } else {
                jbmx_limits[i] = prog->jump_block_max_global;
            }
        }
        for (i = 0; i < prog->block_count; i++) {
            uint32_t id = block_ids[i];
            uint32_t off = (uint32_t)offs[i].abs_offset;
            fwrite(&id, 1, 4, f);
            fwrite(&off, 1, 4, f);
        }
        fwrite(code.buf, 1, code.len, f);
        if (flat_fb_write_plin_section(f, (uint32_t)compile_ctx.panic_sites.count,
                                        compile_ctx.panic_sites.items) != 0) {
            fclose(f);
            snprintf(err, err_size, "failed to write PLIN section");
            free(jbmx_limits);
            free(offs);
            free(block_ids);
            free(code.buf);
            free(compile_ctx.panic_sites.items);
            return -1;
        }
        {
            char (*labels)[FGIR_MAX_LABEL] = NULL;
            labels = calloc((size_t)prog->block_count, FGIR_MAX_LABEL);
            if (!labels) {
                fclose(f);
                snprintf(err, err_size, "out of memory");
                free(jbmx_limits);
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            for (li = 0; li < prog->block_count; li++) {
                snprintf(labels[li], FGIR_MAX_LABEL, "%s", prog->blocks[li].label);
            }
            if (flat_fb_write_label_section(f, count, labels) != 0) {
                free(labels);
                fclose(f);
                snprintf(err, err_size, "failed to write block labels");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            free(labels);
        }
        if (fnun_off != 0) {
            FlatFbNativeUnit *units = NULL;
            uint8_t *block_unit = NULL;
            int ui;

            units = calloc((size_t)prog->native_unit_count, sizeof(FlatFbNativeUnit));
            block_unit = malloc((size_t)prog->block_count);
            if (!units || !block_unit) {
                free(units);
                free(block_unit);
                fclose(f);
                snprintf(err, err_size, "out of memory");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            for (ui = 0; ui < prog->native_unit_count; ui++) {
                units[ui].decl_count = prog->native_units[ui].decl_count;
                memcpy(units[ui].decls, prog->native_units[ui].decls,
                       sizeof(units[ui].decls));
            }
            for (li = 0; li < prog->block_count; li++) {
                int ui2 = prog->blocks[li].native_unit_index;
                if (ui2 < 0 || ui2 >= prog->native_unit_count) {
                    ui2 = 0;
                }
                block_unit[li] = (uint8_t)ui2;
            }
            if (flat_fb_write_fnun_section(f, prog->native_unit_count, units, count,
                                           block_unit) != 0) {
                free(units);
                free(block_unit);
                fclose(f);
                snprintf(err, err_size, "failed to write native unit section");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            free(units);
            free(block_unit);
        }
        {
            FlatFbFunctionEntry *ftab = NULL;
            int fi;

            ftab = calloc((size_t)prog->function_count, sizeof(FlatFbFunctionEntry));
            if (!ftab && prog->function_count > 0) {
                fclose(f);
                snprintf(err, err_size, "out of memory");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            for (fi = 0; fi < prog->function_count; fi++) {
                const FgirFunction *fn = &prog->functions[fi];
                int bi;

                int pj;
                int rj;
                snprintf(ftab[fi].name, sizeof ftab[fi].name, "%s", fn->name);
                ftab[fi].return_count = (uint8_t)fn->return_count;
                for (rj = 0; rj < fn->return_count; rj++) {
                    snprintf(ftab[fi].return_names[rj], sizeof ftab[fi].return_names[rj], "%s",
                             fn->return_names[rj]);
                    ftab[fi].return_has_type_arr[rj] = fn->return_has_type_arr[rj];
                    snprintf(ftab[fi].return_type_spec_arr[rj],
                             sizeof ftab[fi].return_type_spec_arr[rj], "%s",
                             fn->return_type_spec_arr[rj]);
                }
                snprintf(ftab[fi].return_name, sizeof ftab[fi].return_name, "%s", fn->return_name);
                ftab[fi].param_count = (uint8_t)fn->param_count;
                ftab[fi].func_vcx_slots = fn->func_vcx_slots;
                ftab[fi].return_has_type = fn->return_has_type;
                snprintf(ftab[fi].return_type_spec, sizeof ftab[fi].return_type_spec, "%s",
                         fn->return_type_spec);
                for (pj = 0; pj < fn->param_count; pj++) {
                    ftab[fi].param_has_type[pj] = fn->param_has_type[pj];
                    snprintf(ftab[fi].param_type_spec[pj], sizeof ftab[fi].param_type_spec[pj],
                             "%s", fn->param_type_spec[pj]);
                }
                ftab[fi].def_tag_has_section = fn->def_tag_has_section;
                snprintf(ftab[fi].def_tag_canonical, sizeof ftab[fi].def_tag_canonical, "%s",
                         fn->def_tag_canonical);
                for (bi = 0; bi < prog->block_count; bi++) {
                    if (strcmp(prog->blocks[bi].label, fn->impl_label) == 0) {
                        ftab[fi].impl_block_id = block_ids[bi];
                    }
                    if (strcmp(prog->blocks[bi].label, fn->executor_label) == 0) {
                        ftab[fi].executor_block_id = block_ids[bi];
                    }
                }
            }
            if (flat_fb_write_ffun_section(f, (uint16_t)prog->function_count, ftab) != 0) {
                free(ftab);
                fclose(f);
                snprintf(err, err_size, "failed to write FFUN");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            free(ftab);
        }
        schm_off = (uint32_t)ftell(f);
        if (flat_fb_write_schm_section(f, &schema_catalog, FLAT_FB_FORMAT_VERSION) != 0) {
            fclose(f);
            snprintf(err, err_size, "failed to write SCHM");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        jbmx_off = (uint32_t)ftell(f);
        if (flat_fb_write_jbmx_section(f, count, jbmx_limits) != 0) {
            fclose(f);
            snprintf(err, err_size, "failed to write JBMX");
            free(jbmx_limits);
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        free(jbmx_limits);
        jbmx_limits = NULL;
        if (flat_fb_write_block_params_section(f, count, bpar) != 0) {
            free(bpar);
            fclose(f);
            snprintf(err, err_size, "failed to write BPAR");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        free(bpar);
        bpar = NULL;
        if (fseek(f, 28, SEEK_SET) != 0 ||
            fwrite(&schm_off, 1, 4, f) != 4) {
            fclose(f);
            snprintf(err, err_size, "failed to patch SCHM offset");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        if (fseek(f, 32, SEEK_SET) != 0 || fwrite(&jbmx_off, 1, 4, f) != 4) {
            fclose(f);
            snprintf(err, err_size, "failed to patch JBMX offset");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        if (fseek(f, 0, SEEK_END) != 0) {
            fclose(f);
            snprintf(err, err_size, "failed to seek end after JBMX patch");
            free(offs);
            free(block_ids);
            free(code.buf);
            return -1;
        }
        if (prog->optional_native_count > 0) {
            if (fseek(f, 0, SEEK_END) != 0) {
                fclose(f);
                snprintf(err, err_size, "failed to seek before FNAT");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            native_off = (uint32_t)ftell(f);
            if (fseek(f, 8, SEEK_SET) != 0 || fwrite(&native_off, 1, 4, f) != 4) {
                fclose(f);
                snprintf(err, err_size, "failed to patch native offset");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
            fseek(f, 0, SEEK_END);
        }
        if (native_off != 0 && prog->optional_native_count > 0) {
            if (flat_fb_write_native_section(f, prog->optional_native_count,
                                             prog->optional_natives) != 0) {
                fclose(f);
                snprintf(err, err_size, "failed to write native manifest");
                free(offs);
                free(block_ids);
                free(code.buf);
                return -1;
            }
        }
    }
    fclose(f);
    free(offs);
    free(block_ids);
    free(code.buf);
    free(compile_ctx.panic_sites.items);
    return 0;
}
