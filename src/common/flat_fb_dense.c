#include "flat_fb_dense.h"

#include "flat_ascii.h"
#include "flat_str.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void flat_fb_dense_catalog_init(FlatFbDenseCatalog *cat) {
    if (!cat) {
        return;
    }
    memset(cat, 0, sizeof *cat);
}

static const char *dense_unit_ref_value(const FgirDenseUnit *unit,
                                        const FgirDenseOperand *ref) {
    const FgirDenseTable *table = NULL;
    if (!unit || !ref) return NULL;
    switch (ref->kind) {
    case FGIR_DENSE_REF_POOL: table = &unit->pool; break;
    case FGIR_DENSE_REF_SLOT: table = &unit->slots; break;
    case FGIR_DENSE_REF_NATIVE: table = &unit->natives; break;
    case FGIR_DENSE_REF_DEF: table = &unit->defs; break;
    default: return NULL;
    }
    if (ref->index >= table->count) return NULL;
    return table->items[ref->index];
}

static int dense_text_append(char *out, size_t out_size, size_t *used,
                             const char *value) {
    size_t n;
    if (!out || !used || !value || *used >= out_size) return -1;
    n = strlen(value);
    if (n >= out_size - *used) return -1;
    memcpy(out + *used, value, n + 1);
    *used += n;
    return 0;
}

int flat_fb_dense_lower_fc_operands(const FgirProgram *prog, const FgirBlock *block,
                                    const FgirInstr *instr, char *args, size_t args_size,
                                    char rets[FGIR_MAX_FUNC_RETURNS][64], int *ret_count) {
    const FgirDenseUnit *unit;
    const char *tag = NULL;
    size_t used = 0;
    int i, total;
    if (!prog || !block || !instr || !args || !args_size || !rets || !ret_count) return -1;
    if (instr->dense_op != FGIR_DENSE_OP_FC) return 0;
    if (block->dense_unit_index < 0 || block->dense_unit_index >= prog->dense_unit_count)
        return -1;
    unit = &prog->dense_units[block->dense_unit_index];
    total = 1 + (int)instr->dense_arg_count + (int)instr->dense_result_count;
    if (instr->dense_operand_count != total || total > FGIR_DENSE_MAX_OPERANDS ||
        instr->dense_operands[0].kind != FGIR_DENSE_REF_DEF ||
        !dense_unit_ref_value(unit, &instr->dense_operands[0]) ||
        strcmp(dense_unit_ref_value(unit, &instr->dense_operands[0]), instr->func_name) != 0 ||
        instr->dense_result_count > FGIR_MAX_FUNC_RETURNS ||
        instr->dense_arg_count > FGIR_MAX_FUNC_PARAMS) return -1;
    args[0] = '\0';
    for (i = 0; i < (int)instr->dense_arg_count; i++) {
        const FgirDenseOperand *ref = &instr->dense_operands[1 + i];
        const char *value = dense_unit_ref_value(unit, ref);
        if (ref->kind != FGIR_DENSE_REF_SLOT || !value) return -1;
        if (i && dense_text_append(args, args_size, &used, ",") != 0) return -1;
        if (dense_text_append(args, args_size, &used, value) != 0) return -1;
    }
    /* Preserve only the already-parsed dynamic tag expression; argument and
     * result bindings are sourced exclusively from the structured operands. */
    {
        const char *semi = strchr(instr->func_args, ';');
        if (semi) {
            tag = semi + 1;
            while (*tag && flat_ascii_is_space((unsigned char)*tag)) tag++;
            if (*tag) {
                if (dense_text_append(args, args_size, &used, " ; ") != 0 ||
                    dense_text_append(args, args_size, &used, tag) != 0) return -1;
            }
        }
    }
    for (i = 0; i < (int)instr->dense_result_count; i++) {
        const FgirDenseOperand *ref = &instr->dense_operands[1 + instr->dense_arg_count + i];
        const char *value = dense_unit_ref_value(unit, ref);
        if (ref->kind != FGIR_DENSE_REF_SLOT || !value || strlen(value) >= 64) return -1;
        snprintf(rets[i], 64, "%s", value);
    }
    *ret_count = (int)instr->dense_result_count;
    return 1;
}

int flat_fb_dense_lower_call_block(const FgirProgram *prog, const FgirBlock *block,
                                   const FgirInstr *instr, char *target, size_t target_size,
                                   char *bind, size_t bind_size) {
    const FgirDenseUnit *unit;
    const char *value;
    if (!prog || !block || !instr || !target || !target_size || !bind || !bind_size) return -1;
    if (instr->dense_op != FGIR_DENSE_OP_CB) return 0;
    if (block->dense_unit_index < 0 || block->dense_unit_index >= prog->dense_unit_count ||
        instr->dense_operand_count != 1) return -1;
    unit = &prog->dense_units[block->dense_unit_index];
    value = dense_unit_ref_value(unit, &instr->dense_operands[0]);
    if (!value || strlen(value) >= target_size) return -1;
    snprintf(target, target_size, "%s", value);
    bind[0] = '\0';
    if (instr->dense_has_bind) {
        value = dense_unit_ref_value(unit, &instr->dense_bind);
        if (!value || instr->dense_bind.kind != FGIR_DENSE_REF_SLOT ||
            strlen(value) >= bind_size) return -1;
        snprintf(bind, bind_size, "%s", value);
    }
    return 1;
}

int flat_fb_dense_lower_bindings(const FgirProgram *prog, const FgirBlock *block,
                                 const FgirInstr *instr,
                                 char names[FGIR_MAX_FUNC_RETURNS][64], int *count) {
    const FgirDenseUnit *unit;
    const FgirDenseOperand *refs[FGIR_MAX_FUNC_RETURNS];
    int n = 0;
    int i;
    if (!prog || !block || !instr || !names || !count) return -1;
    *count = 0;
    if (instr->dense_op == FGIR_DENSE_OP_NONE) return 0;
    if (block->dense_unit_index < 0 || block->dense_unit_index >= prog->dense_unit_count)
        return -1;
    unit = &prog->dense_units[block->dense_unit_index];
    switch (instr->dense_op) {
    case FGIR_DENSE_OP_NA:
    case FGIR_DENSE_OP_CB:
        if (instr->dense_has_bind) {
            if (instr->dense_bind.kind != FGIR_DENSE_REF_SLOT) return -1;
            refs[n++] = &instr->dense_bind;
        }
        break;
    case FGIR_DENSE_OP_FC:
        if (instr->dense_result_count > FGIR_MAX_FUNC_RETURNS ||
            instr->dense_operand_count != 1 + instr->dense_arg_count + instr->dense_result_count)
            return -1;
        for (i = 0; i < (int)instr->dense_result_count; i++) {
            const FgirDenseOperand *ref = &instr->dense_operands[1 + instr->dense_arg_count + i];
            if (ref->kind != FGIR_DENSE_REF_SLOT) return -1;
            refs[n++] = ref;
        }
        break;
    case FGIR_DENSE_OP_LOOP:
        if (instr->kind == FGIR_FOREACH || instr->kind == FGIR_FOR) {
            if (instr->dense_operand_count != 2 ||
                instr->dense_operands[1].kind != FGIR_DENSE_REF_SLOT) return -1;
            refs[n++] = &instr->dense_operands[1];
        } else if (instr->kind == FGIR_WHILE || instr->kind == FGIR_DOWHILE) {
            if (instr->dense_operand_count != 1) return -1;
            if (instr->dense_operands[0].kind == FGIR_DENSE_REF_SLOT)
                refs[n++] = &instr->dense_operands[0];
        }
        break;
    default:
        break;
    }
    for (i = 0; i < n; i++) {
        const char *value = dense_unit_ref_value(unit, refs[i]);
        if (!value || !value[0] || strlen(value) >= sizeof names[i]) return -1;
        snprintf(names[i], sizeof names[i], "%s", value);
    }
    *count = n;
    return 1;
}

int flat_fb_dense_lower_text(const FgirProgram *prog, const FgirBlock *block,
                             const FgirInstr *instr, char *out, size_t out_size) {
    const FgirDenseUnit *unit;
    const char *a, *b;
    size_t used = 0;
    int i;
    if (!prog || !block || !instr || !out || out_size == 0) return -1;
    out[0] = '\0';
    if (instr->dense_op == FGIR_DENSE_OP_NONE) return 0;
    if (block->dense_unit_index < 0 || block->dense_unit_index >= prog->dense_unit_count)
        return -1;
    unit = &prog->dense_units[block->dense_unit_index];
    switch (instr->dense_op) {
    case FGIR_DENSE_OP_AS:
        if (instr->dense_operand_count != 2 ||
            instr->dense_operands[0].kind != FGIR_DENSE_REF_SLOT ||
            !(a = dense_unit_ref_value(unit, &instr->dense_operands[0])) ||
            !(b = dense_unit_ref_value(unit, &instr->dense_operands[1]))) return -1;
        if (dense_text_append(out, out_size, &used, a) ||
            dense_text_append(out, out_size, &used, " = ") ||
            dense_text_append(out, out_size, &used, b)) return -1;
        return 1;
    case FGIR_DENSE_OP_GU:
        if (instr->dense_operand_count != 2 || !instr->dense_operator[0] ||
            !(a = dense_unit_ref_value(unit, &instr->dense_operands[0])) ||
            !(b = dense_unit_ref_value(unit, &instr->dense_operands[1]))) return -1;
        if (dense_text_append(out, out_size, &used, a) ||
            dense_text_append(out, out_size, &used, " ") ||
            dense_text_append(out, out_size, &used, instr->dense_operator) ||
            dense_text_append(out, out_size, &used, " ") ||
            dense_text_append(out, out_size, &used, b)) return -1;
        return 1;
    case FGIR_DENSE_OP_NA:
        if (instr->dense_operand_count < 1 ||
            instr->dense_operands[0].kind != FGIR_DENSE_REF_NATIVE ||
            !(a = dense_unit_ref_value(unit, &instr->dense_operands[0]))) return -1;
        if (dense_text_append(out, out_size, &used, a) ||
            dense_text_append(out, out_size, &used, "(")) return -1;
        for (i = 1; i < instr->dense_operand_count; i++) {
            b = dense_unit_ref_value(unit, &instr->dense_operands[i]);
            if (!b || (i > 1 && dense_text_append(out, out_size, &used, ", ")) ||
                dense_text_append(out, out_size, &used, b)) return -1;
        }
        if (dense_text_append(out, out_size, &used, ")")) return -1;
        if (instr->dense_has_bind) {
            b = dense_unit_ref_value(unit, &instr->dense_bind);
            if (!b || dense_text_append(out, out_size, &used, " -> ") ||
                dense_text_append(out, out_size, &used, b)) return -1;
        }
        return 1;
    case FGIR_DENSE_OP_CB:
        if (instr->dense_operand_count != 1 ||
            !(a = dense_unit_ref_value(unit, &instr->dense_operands[0]))) return -1;
        if (dense_text_append(out, out_size, &used, "call block ") ||
            dense_text_append(out, out_size, &used, a)) return -1;
        if (instr->dense_has_bind) {
            b = dense_unit_ref_value(unit, &instr->dense_bind);
            if (!b || dense_text_append(out, out_size, &used, " -> ") ||
                dense_text_append(out, out_size, &used, b)) return -1;
        }
        return 1;
    case FGIR_DENSE_OP_JP:
        if (!instr->call_target[0]) return -1;
        if (dense_text_append(out, out_size, &used, "jump ") ||
            dense_text_append(out, out_size, &used, instr->call_target)) return -1;
        return 1;
    case FGIR_DENSE_OP_LOOP:
        if (instr->kind == FGIR_FOREACH || instr->kind == FGIR_FOR) {
            if (instr->dense_operand_count != 2 ||
                !(a = dense_unit_ref_value(unit, &instr->dense_operands[0])) ||
                !(b = dense_unit_ref_value(unit, &instr->dense_operands[1])) ||
                !instr->foreach_block[0]) return -1;
            if (dense_text_append(out, out_size, &used,
                                  instr->kind == FGIR_FOREACH ? "foreach(" : "for(") ||
                dense_text_append(out, out_size, &used, a) ||
                dense_text_append(out, out_size, &used, ", ") ||
                dense_text_append(out, out_size, &used, b) ||
                dense_text_append(out, out_size, &used, ", '") ||
                dense_text_append(out, out_size, &used, instr->foreach_block) ||
                dense_text_append(out, out_size, &used, "')")) return -1;
            return 1;
        }
        if (instr->kind == FGIR_WHILE || instr->kind == FGIR_DOWHILE) {
            if (instr->dense_operand_count != 1 ||
                !(a = dense_unit_ref_value(unit, &instr->dense_operands[0])) ||
                !instr->foreach_block[0]) return -1;
            if (dense_text_append(out, out_size, &used,
                                  instr->kind == FGIR_WHILE ? "while(" : "dowhile(") ||
                dense_text_append(out, out_size, &used, a) ||
                dense_text_append(out, out_size, &used, ", '") ||
                dense_text_append(out, out_size, &used, instr->foreach_block) ||
                dense_text_append(out, out_size, &used, "')")) return -1;
            return 1;
        }
        if (instr->kind == FGIR_LOOP && instr->foreach_block[0]) {
            if (dense_text_append(out, out_size, &used, "loop('") ||
                dense_text_append(out, out_size, &used, instr->foreach_block) ||
                dense_text_append(out, out_size, &used, "')")) return -1;
            return 1;
        }
        return -1;
    case FGIR_DENSE_OP_PANIC:
        if (instr->kind == FGIR_RAISE_PANIC) {
            if (dense_text_append(out, out_size, &used, "PANIC")) return -1;
            return 1;
        }
        if (instr->kind == FGIR_PANIC_RESET) {
            if (dense_text_append(out, out_size, &used, "panicReset()")) return -1;
            return 1;
        }
        if (instr->kind == FGIR_PANIC_REASON || instr->kind == FGIR_PANIC_LOC) {
            if (instr->dense_operand_count != 1 ||
                instr->dense_operands[0].kind != FGIR_DENSE_REF_SLOT ||
                !(a = dense_unit_ref_value(unit, &instr->dense_operands[0]))) return -1;
            if (dense_text_append(out, out_size, &used,
                                  instr->kind == FGIR_PANIC_REASON ? "panicReason() -> " : "panicLoc() -> ") ||
                dense_text_append(out, out_size, &used, a)) return -1;
            return 1;
        }
        return -1;
    case FGIR_DENSE_OP_FC:
        return 0;
    default:
        return 0;
    }
}

static int append_pool_token(FlatFbDenseCatalog *cat, const char *tok, const char *path, int line_no,
                             char *err, size_t err_size) {
    if (!tok || tok[0] == '\0') {
        return 0;
    }
    if (cat->pool_count >= FLAT_FB_DENSE_POOL_MAX) {
        snprintf(err, err_size, "%s:%d: @fb:pool capacity exceeded", path, line_no);
        return -1;
    }
  if (strlen(tok) >= sizeof cat->pool[0]) {
        snprintf(err, err_size, "%s:%d: @fb:pool literal too long", path, line_no);
        return -1;
    }
    snprintf(cat->pool[cat->pool_count], sizeof cat->pool[cat->pool_count], "%s", tok);
    cat->pool_count++;
    return 0;
}

static int append_native_token(FlatFbDenseCatalog *cat, const char *tok, const char *path, int line_no,
                               char *err, size_t err_size) {
    if (!tok || tok[0] == '\0') {
        return 0;
    }
    if (cat->natives_count >= FLAT_FB_DENSE_NATIVES_MAX) {
        snprintf(err, err_size, "%s:%d: @fb:natives capacity exceeded", path, line_no);
        return -1;
    }
    if (strlen(tok) >= sizeof cat->natives[0]) {
        snprintf(err, err_size, "%s:%d: @fb:natives name too long", path, line_no);
        return -1;
    }
    snprintf(cat->natives[cat->natives_count], sizeof cat->natives[cat->natives_count], "%s", tok);
    cat->natives_count++;
    return 0;
}

static int append_def_token(FlatFbDenseCatalog *cat, const char *tok, const char *path, int line_no,
                            char *err, size_t err_size) {
    if (!tok || tok[0] == '\0') return 0;
    if (cat->defs_count >= FLAT_FB_DENSE_DEFS_MAX) {
        snprintf(err, err_size, "%s:%d: @fb:defs capacity exceeded", path, line_no);
        return -1;
    }
    if (strlen(tok) >= sizeof cat->defs[0] || strpbrk(tok, "(),;-> \t") != NULL) {
        snprintf(err, err_size, "%s:%d: bad @fb:defs name: %s", path, line_no, tok);
        return -1;
    }
    snprintf(cat->defs[cat->defs_count++], sizeof cat->defs[0], "%s", tok);
    return 0;
}

static int append_slot_token(FlatFbDenseCatalog *cat, const char *tok, const char *path, int line_no,
                             char *err, size_t err_size) {
    const char *p;
    if (!tok || tok[0] == '\0') {
        return 0;
    }
    if (cat->slots_count >= FLAT_FB_DENSE_SLOTS_MAX) {
        snprintf(err, err_size, "%s:%d: @fb:slots capacity exceeded", path, line_no);
        return -1;
    }
    p = tok;
    if (!flat_ascii_is_alpha((unsigned char)*p) && *p != '_') {
        snprintf(err, err_size, "%s:%d: bad @fb:slots name: %s", path, line_no, tok);
        return -1;
    }
    p++;
    while (*p) {
        if (!flat_ascii_is_alnum((unsigned char)*p) && *p != '_' && *p != '-') {
            snprintf(err, err_size, "%s:%d: bad @fb:slots name: %s", path, line_no, tok);
            return -1;
        }
        p++;
    }
    if (strlen(tok) >= sizeof cat->slots[0]) {
        snprintf(err, err_size, "%s:%d: @fb:slots name too long", path, line_no);
        return -1;
    }
    snprintf(cat->slots[cat->slots_count], sizeof cat->slots[cat->slots_count], "%s", tok);
    cat->slots_count++;
    return 0;
}

static int tokenize_body_line(char *line, int (*on_token)(FlatFbDenseCatalog *, const char *, const char *, int,
                                                          char *, size_t),
                              FlatFbDenseCatalog *cat, const char *path, int line_no, char *err,
                              size_t err_size) {
    char *p = line;
    int in_s = 0;
    int in_d = 0;
    char tok[FGIR_MAX_LINE];
    size_t tl = 0;

    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (!in_s && !in_d) {
            if (flat_ascii_is_space(c)) {
                if (tl > 0) {
                    tok[tl] = '\0';
                    if (on_token(cat, tok, path, line_no, err, err_size) != 0) {
                        return -1;
                    }
                    tl = 0;
                }
                p++;
                continue;
            }
            if (c == '\'') {
                if (tl > 0) {
                    snprintf(err, err_size, "%s:%d: malformed catalog token", path, line_no);
                    return -1;
                }
                in_s = 1;
                tok[tl++] = (char)c;
                p++;
                continue;
            }
            if (c == '"') {
                if (tl > 0) {
                    snprintf(err, err_size, "%s:%d: malformed catalog token", path, line_no);
                    return -1;
                }
                in_d = 1;
                tok[tl++] = (char)c;
                p++;
                continue;
            }
        }
        if (in_s) {
            if (tl + 1 >= sizeof tok) {
                snprintf(err, err_size, "%s:%d: catalog token too long", path, line_no);
                return -1;
            }
            tok[tl++] = (char)c;
            if (c == '\'' && (tl < 2 || tok[tl - 2] != '\\')) {
                in_s = 0;
            }
            p++;
            continue;
        }
        if (in_d) {
            if (tl + 1 >= sizeof tok) {
                snprintf(err, err_size, "%s:%d: catalog token too long", path, line_no);
                return -1;
            }
            tok[tl++] = (char)c;
            if (c == '"' && (tl < 2 || tok[tl - 2] != '\\')) {
                in_d = 0;
            }
            p++;
            continue;
        }
        if (tl + 1 >= sizeof tok) {
            snprintf(err, err_size, "%s:%d: catalog token too long", path, line_no);
            return -1;
        }
        tok[tl++] = (char)c;
        p++;
    }
    if (in_s || in_d) {
        snprintf(err, err_size, "%s:%d: unclosed quote in catalog", path, line_no);
        return -1;
    }
    if (tl > 0) {
        tok[tl] = '\0';
        if (on_token(cat, tok, path, line_no, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}

int flat_fb_dense_append_body_line(const char *body_trimmed, FlatFbDenseCatalog *cat,
                                   FlatFbSectionKind section, const char *path, int line_no,
                                   char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];

    if (!body_trimmed || !cat || section == FLAT_FB_SECTION_NONE) {
        return -1;
    }
    if (strlen(body_trimmed) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: catalog body line too long", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", body_trimmed);
    switch (section) {
    case FLAT_FB_SECTION_POOL:
        return tokenize_body_line(buf, append_pool_token, cat, path, line_no, err, err_size);
    case FLAT_FB_SECTION_NATIVES:
        return tokenize_body_line(buf, append_native_token, cat, path, line_no, err, err_size);
    case FLAT_FB_SECTION_SLOTS:
        return tokenize_body_line(buf, append_slot_token, cat, path, line_no, err, err_size);
    case FLAT_FB_SECTION_DEFS:
        return tokenize_body_line(buf, append_def_token, cat, path, line_no, err, err_size);
    default:
        snprintf(err, err_size, "%s:%d: internal catalog error", path, line_no);
        return -1;
    }
}

int flat_fb_dense_parse_header_line(const char *line, FlatFbDenseCatalog *cat,
                                    FlatFbSectionKind *section_out, const char *path, int line_no,
                                    char *err, size_t err_size) {
    const char *p;

    if (!line || !cat || !section_out) {
        return 0;
    }
    p = line;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (strncmp(p, "@fb:", 4) != 0) {
        return 0;
    }
    p += 4;
    if (strcmp(p, "pool") == 0) {
        *section_out = FLAT_FB_SECTION_POOL;
        return 1;
    }
    if (strcmp(p, "natives") == 0) {
        *section_out = FLAT_FB_SECTION_NATIVES;
        return 1;
    }
    if (strcmp(p, "slots") == 0) {
        *section_out = FLAT_FB_SECTION_SLOTS;
        return 1;
    }
    if (strcmp(p, "defs") == 0) {
        *section_out = FLAT_FB_SECTION_DEFS;
        return 1;
    }
    snprintf(err, err_size, "%s:%d: unknown @fb directive", path, line_no);
    return -1;
}

static int parse_index_ref(const char *tok, char kind, int max_count, int *idx_out, const char *path,
                           int line_no, char *err, size_t err_size) {
    const char *d;
    long v;
    char *end;

    if (!tok || tok[0] != kind) {
        return 0;
    }
    d = tok + 1;
    if (!flat_ascii_is_digit((unsigned char)*d)) {
        return 0;
    }
    v = strtol(d, &end, 10);
    if (end == d || *end != '\0' || v < 0 || v >= max_count) {
        snprintf(err, err_size, "%s:%d: bad catalog ref: %s", path, line_no, tok);
        return -1;
    }
    *idx_out = (int)v;
    return 1;
}

static int resolve_def_name(const char *tok, const FlatFbDenseCatalog *cat, char *out,
                            size_t out_sz, const char *path, int line_no, char *err,
                            size_t err_size) {
    int idx = -1;
    if (parse_index_ref(tok, 'd', cat->defs_count, &idx, path, line_no, err, err_size) < 0)
        return -1;
    if (idx < 0) {
        snprintf(err, err_size, "%s:%d: expected function ref dN: %s", path, line_no, tok);
        return -1;
    }
    if (strlen(cat->defs[idx]) >= out_sz) {
        snprintf(err, err_size, "%s:%d: function name too long", path, line_no);
        return -1;
    }
    snprintf(out, out_sz, "%s", cat->defs[idx]);
    return 0;
}

static int resolve_operand_text(const char *tok, const FlatFbDenseCatalog *cat, char *out,
                                size_t out_sz, const char *path, int line_no, char *err,
                                size_t err_size) {
    int idx;

    if (!tok || !out || out_sz == 0) {
        return -1;
    }
    idx = -1;
    if (parse_index_ref(tok, 'p', cat->pool_count, &idx, path, line_no, err, err_size) < 0) {
        return -1;
    }
    if (idx >= 0) {
        snprintf(out, out_sz, "%s", cat->pool[idx]);
        return 0;
    }
    idx = -1;
    if (parse_index_ref(tok, 's', cat->slots_count, &idx, path, line_no, err, err_size) < 0) {
        return -1;
    }
    if (idx >= 0) {
        snprintf(out, out_sz, "%s", cat->slots[idx]);
        return 0;
    }
    idx = -1;
    if (parse_index_ref(tok, 'n', cat->natives_count, &idx, path, line_no, err, err_size) < 0) {
        return -1;
    }
    if (idx >= 0) {
        snprintf(err, err_size, "%s:%d: n-index is not a value operand: %s", path, line_no, tok);
        return -1;
    }
    if (strlen(tok) >= out_sz) {
        snprintf(err, err_size, "%s:%d: operand too long", path, line_no);
        return -1;
    }
    snprintf(out, out_sz, "%s", tok);
    return 0;
}

static int resolve_native_name(const char *tok, const FlatFbDenseCatalog *cat, char *out,
                               size_t out_sz, const char *path, int line_no, char *err,
                               size_t err_size) {
    int idx;

    idx = -1;
    if (parse_index_ref(tok, 'n', cat->natives_count, &idx, path, line_no, err, err_size) < 0) {
        return -1;
    }
    if (idx >= 0) {
        snprintf(out, out_sz, "%s", cat->natives[idx]);
        return 0;
    }
    if (strchr(tok, '.') == NULL) {
        snprintf(err, err_size, "%s:%d: expected native name or n-index: %s", path, line_no, tok);
        return -1;
    }
    if (strlen(tok) >= out_sz) {
        snprintf(err, err_size, "%s:%d: native name too long", path, line_no);
        return -1;
    }
    snprintf(out, out_sz, "%s", tok);
    return 0;
}

static int resolve_slot_lhs(const char *tok, const FlatFbDenseCatalog *cat, char *out, size_t out_sz,
                            const char *path, int line_no, char *err, size_t err_size) {
    int idx;

    idx = -1;
    if (parse_index_ref(tok, 's', cat->slots_count, &idx, path, line_no, err, err_size) < 0) {
        return -1;
    }
    if (idx >= 0) {
        snprintf(out, out_sz, "%s", cat->slots[idx]);
        return 0;
    }
    snprintf(err, err_size, "%s:%d: expected slot ref sN: %s", path, line_no, tok);
    return -1;
}


static int dense_structured_ref(const char *tok, const FlatFbDenseCatalog *cat,
                                FgirDenseOperand *out, const char *path, int line_no,
                                char *err, size_t err_size) {
    int idx = -1;
    int rc;
    if (!tok || !cat || !out) return -1;
    rc = parse_index_ref(tok, 'p', cat->pool_count, &idx, path, line_no, err, err_size);
    if (rc < 0) return -1;
    if (rc > 0) {
        out->kind = FGIR_DENSE_REF_POOL;
        out->index = (uint32_t)idx;
        return 1;
    }
    idx = -1;
    rc = parse_index_ref(tok, 's', cat->slots_count, &idx, path, line_no, err, err_size);
    if (rc < 0) return -1;
    if (rc > 0) {
        out->kind = FGIR_DENSE_REF_SLOT;
        out->index = (uint32_t)idx;
        return 1;
    }
    /* Raw literals remain supported by the legacy text representation only. */
    return 0;
}

static int dense_structured_native_ref(const char *tok, const FlatFbDenseCatalog *cat,
                                       FgirDenseOperand *out, const char *path, int line_no,
                                       char *err, size_t err_size) {
    int idx = -1;
    int rc = parse_index_ref(tok, 'n', cat->natives_count, &idx, path, line_no, err, err_size);
    if (rc < 0) return -1;
    if (rc == 0) {
        int i;
        for (i = 0; i < cat->natives_count; i++) {
            if (strcmp(tok, cat->natives[i]) == 0) { idx = i; break; }
        }
        if (idx < 0) return 0;
    }
    out->kind = FGIR_DENSE_REF_NATIVE;
    out->index = (uint32_t)idx;
    return 1;
}

int flat_fb_dense_populate_structured(const char *line, const FlatFbDenseCatalog *cat,
                                      FgirInstr *instr, const char *path, int line_no,
                                      char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE];
    char *tok[64];
    int count = 0;
    char *p;
    int rc;
    if (!line || !cat || !instr || strlen(line) >= sizeof buf) return -1;
    snprintf(buf, sizeof buf, "%s", line);
    p = buf;
    while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
    while (*p) {
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (!*p) break;
        if (count >= (int)(sizeof tok / sizeof tok[0])) return 0;
        tok[count++] = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        if (*p) *p++ = '\0';
    }
    if (count == 0) return -1;
    instr->dense_op = FGIR_DENSE_OP_NONE;
    instr->dense_operand_count = 0;
    instr->dense_arg_count = 0;
    instr->dense_result_count = 0;
    instr->dense_has_bind = 0;
    instr->dense_operator[0] = '\0';
    memset(instr->dense_operands, 0, sizeof instr->dense_operands);
    memset(&instr->dense_bind, 0, sizeof instr->dense_bind);

    /* Function calls have a richer grammar (optional tag expression and multiple
     * result slots), so parse their references from the original dense segment. */
    if (strcmp(tok[0], "fc") == 0) {
        char fcbuf[FGIR_MAX_LINE];
        char *q;
        int def_idx = -1;
        int saw_arrow = 0;
        int saw_tag = 0;
        int fc_arg_count = 0;
        int fc_result_count = 0;
        if (count < 4 || strlen(line) >= sizeof fcbuf) return 0;
        snprintf(fcbuf, sizeof fcbuf, "%s", line);
        q = fcbuf;
        while (*q && !flat_ascii_is_space((unsigned char)*q)) q++;
        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        {
            char *start = q;
            while (*q && !flat_ascii_is_space((unsigned char)*q)) q++;
            if (*q) *q++ = '\0';
            rc = parse_index_ref(start, 'd', cat->defs_count, &def_idx,
                                 path, line_no, err, err_size);
            if (rc <= 0) return rc;
        }
        instr->dense_operands[0].kind = FGIR_DENSE_REF_DEF;
        instr->dense_operands[0].index = (uint32_t)def_idx;
        instr->dense_operand_count = 1;
        while (*q) {
            char *start;
            char *end;
            FgirDenseOperand ref;
            while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
            if (!*q) break;
            if (q[0] == ';') {
                saw_tag = 1;
                q++;
                while (*q && !(q[0] == '-' && q[1] == '>')) q++;
                if (!*q) return 0;
                continue;
            }
            if (q[0] == '-' && q[1] == '>') {
                saw_arrow = 1;
                q += 2;
                while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
                if (!*q) return 0;
                while (*q) {
                    while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
                    if (!*q) break;
                    start = q;
                    while (*q && !flat_ascii_is_space((unsigned char)*q)) q++;
                    end = q;
                    if (end > start && end[-1] == ';') end--;
                    if (end == start || instr->dense_operand_count >= FGIR_DENSE_MAX_OPERANDS)
                        return 0;
                    {
                        char word[64];
                        size_t n = (size_t)(end - start);
                        if (n >= sizeof word) return 0;
                        memcpy(word, start, n); word[n] = '\0';
                        rc = dense_structured_ref(word, cat, &ref, path, line_no, err, err_size);
                    }
                    if (rc <= 0 || ref.kind != FGIR_DENSE_REF_SLOT) return rc;
                    instr->dense_operands[instr->dense_operand_count++] = ref;
                    fc_result_count++;
                }
                break;
            }
            start = q;
            while (*q && !flat_ascii_is_space((unsigned char)*q) &&
                   !(q[0] == '-' && q[1] == '>')) q++;
            end = q;
            if (end > start && end[-1] == ';') { end--; saw_tag = 1; }
            if (end == start || instr->dense_operand_count >= FGIR_DENSE_MAX_OPERANDS)
                return 0;
            {
                char word[64];
                size_t n = (size_t)(end - start);
                if (n >= sizeof word) return 0;
                memcpy(word, start, n); word[n] = '\0';
                rc = dense_structured_ref(word, cat, &ref, path, line_no, err, err_size);
            }
            if (rc <= 0 || ref.kind != FGIR_DENSE_REF_SLOT) return rc;
            instr->dense_operands[instr->dense_operand_count++] = ref;
            fc_arg_count++;
            if (saw_tag) {
                while (*q && !(q[0] == '-' && q[1] == '>')) q++;
                if (!*q) return 0;
            }
        }
        if (!saw_arrow || fc_result_count == 0) return 0;
        instr->dense_arg_count = (uint8_t)fc_arg_count;
        instr->dense_result_count = (uint8_t)fc_result_count;
        instr->dense_op = FGIR_DENSE_OP_FC;
        return 1;
    }

    if (strcmp(tok[0], "as") == 0) {
        int lhs_idx = -1;
        if (count != 3) return 0;
        rc = parse_index_ref(tok[1], 's', cat->slots_count, &lhs_idx,
                             path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_operands[0].kind = FGIR_DENSE_REF_SLOT;
        instr->dense_operands[0].index = (uint32_t)lhs_idx;
        rc = dense_structured_ref(tok[2], cat, &instr->dense_operands[1],
                                  path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_op = FGIR_DENSE_OP_AS;
        instr->dense_operand_count = 2;
        return 1;
    }
    if (strcmp(tok[0], "gu") == 0) {
        int lhs_idx = -1;
        if (count != 4) return 0;
        rc = parse_index_ref(tok[1], 's', cat->slots_count, &lhs_idx,
                             path, line_no, err, err_size);
        if (rc <= 0) return rc;
        if (strcmp(tok[2], "==") && strcmp(tok[2], "!=") && strcmp(tok[2], "<") &&
            strcmp(tok[2], ">") && strcmp(tok[2], "<=") && strcmp(tok[2], ">=")) return 0;
        instr->dense_operands[0].kind = FGIR_DENSE_REF_SLOT;
        instr->dense_operands[0].index = (uint32_t)lhs_idx;
        rc = dense_structured_ref(tok[3], cat, &instr->dense_operands[1],
                                  path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_op = FGIR_DENSE_OP_GU;
        instr->dense_operand_count = 2;
        snprintf(instr->dense_operator, sizeof instr->dense_operator, "%s", tok[2]);
        return 1;
    }
    if (strcmp(tok[0], "na") == 0) {
        int i, bind_at = -1;
        rc = dense_structured_native_ref(tok[1], cat, &instr->dense_operands[0],
                                         path, line_no, err, err_size);
        if (rc <= 0) return rc;
        for (i = 2; i < count; i++) {
            if (strcmp(tok[i], "->") == 0) { bind_at = i; break; }
        }
        if (bind_at >= 0) {
            int bind_idx = -1;
            if (bind_at + 2 != count) return 0;
            rc = parse_index_ref(tok[bind_at + 1], 's', cat->slots_count, &bind_idx,
                                 path, line_no, err, err_size);
            if (rc <= 0) return rc;
            instr->dense_bind.kind = FGIR_DENSE_REF_SLOT;
            instr->dense_bind.index = (uint32_t)bind_idx;
            instr->dense_has_bind = 1;
        }
        if ((bind_at >= 0 ? bind_at : count) - 1 > FGIR_DENSE_MAX_OPERANDS - 1) return 0;
        for (i = 2; i < (bind_at >= 0 ? bind_at : count); i++) {
            rc = dense_structured_ref(tok[i], cat,
                                      &instr->dense_operands[instr->dense_operand_count + 1],
                                      path, line_no, err, err_size);
            if (rc <= 0) return rc;
            instr->dense_operand_count++;
        }
        instr->dense_operand_count++; /* native reference is operand zero */
        instr->dense_op = FGIR_DENSE_OP_NA;
        return 1;
    }
    if (strcmp(tok[0], "cb") == 0) {
        int arrow_at = -1;
        int i;
        if (count != 2 && count != 4) return 0;
        rc = dense_structured_ref(tok[1], cat, &instr->dense_operands[0],
                                  path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_operand_count = 1;
        for (i = 2; i < count; i++) if (strcmp(tok[i], "->") == 0) { arrow_at = i; break; }
        if (arrow_at >= 0) {
            int bind_idx = -1;
            if (arrow_at + 2 != count) return 0;
            rc = parse_index_ref(tok[arrow_at + 1], 's', cat->slots_count, &bind_idx,
                                 path, line_no, err, err_size);
            if (rc <= 0) return rc;
            instr->dense_bind.kind = FGIR_DENSE_REF_SLOT;
            instr->dense_bind.index = (uint32_t)bind_idx;
            instr->dense_has_bind = 1;
        }
        instr->dense_op = FGIR_DENSE_OP_CB;
        return 1;
    }
    if (strcmp(tok[0], "jp") == 0) {
        if (count != 2 || tok[1][0] != '#') return 0;
        instr->dense_op = FGIR_DENSE_OP_JP;
        return 1;
    }
    if (strcmp(tok[0], "lp") == 0) {
        if (count != 2 || tok[1][0] != '#') return 0;
        instr->dense_op = FGIR_DENSE_OP_LOOP;
        return 1;
    }
    if (strcmp(tok[0], "wh") == 0 || strcmp(tok[0], "dw") == 0) {
        if (count != 3 || tok[2][0] != '#') return 0;
        rc = dense_structured_ref(tok[1], cat, &instr->dense_operands[0],
                                  path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_operand_count = 1;
        instr->dense_op = FGIR_DENSE_OP_LOOP;
        return 1;
    }
    if (strcmp(tok[0], "fe") == 0 || strcmp(tok[0], "fo") == 0) {
        int item_idx = -1;
        if (count != 4 || tok[3][0] != '#') return 0;
        rc = dense_structured_ref(tok[1], cat, &instr->dense_operands[0],
                                  path, line_no, err, err_size);
        if (rc <= 0) return rc;
        rc = parse_index_ref(tok[2], 's', cat->slots_count, &item_idx,
                             path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_operands[1].kind = FGIR_DENSE_REF_SLOT;
        instr->dense_operands[1].index = (uint32_t)item_idx;
        instr->dense_operand_count = 2;
        instr->dense_op = FGIR_DENSE_OP_LOOP;
        return 1;
    }
    if (strcmp(tok[0], "pn") == 0 || strcmp(tok[0], "px") == 0) {
        if (count != 1) return 0;
        instr->dense_op = FGIR_DENSE_OP_PANIC;
        return 1;
    }
    if (strcmp(tok[0], "pr") == 0 || strcmp(tok[0], "pl") == 0) {
        int slot_idx = -1;
        if (count != 2) return 0;
        rc = parse_index_ref(tok[1], 's', cat->slots_count, &slot_idx,
                             path, line_no, err, err_size);
        if (rc <= 0) return rc;
        instr->dense_operands[0].kind = FGIR_DENSE_REF_SLOT;
        instr->dense_operands[0].index = (uint32_t)slot_idx;
        instr->dense_operand_count = 1;
        instr->dense_op = FGIR_DENSE_OP_PANIC;
        return 1;
    }
    return 0;
}

static int dense_emit_direct_op2(char *seg, const char *op, const FlatFbDenseCatalog *cat,
                                 char *out, size_t out_sz, const char *path, int line_no,
                                 char *err, size_t err_size);

static int known_op2(const char *op) {
    static const char *ops[] = {
        "ok", "fl", "nx", "rt", "na", "as", "gu", "jp", "ca", "cb",
        "fr", "fz", "lp", "wh", "dw", "fe", "fo", "fc",
        "pn", "px", "pr", "pl",
        NULL
    };
    int i;

    for (i = 0; ops[i]; i++) {
        if (strcmp(op, ops[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int expand_segment(char *seg, const FlatFbDenseCatalog *cat, char *out, size_t out_sz,
                          const char *path, int line_no, char *err, size_t err_size) {
    char op[3];
    char *p;

    while (*seg && flat_ascii_is_space((unsigned char)*seg)) {
        seg++;
    }
    if (seg[0] == '\0' || seg[1] == '\0' || !flat_ascii_is_alpha((unsigned char)seg[0]) ||
        !flat_ascii_is_alpha((unsigned char)seg[1])) {
        snprintf(err, err_size, "%s:%d: expected op2 segment", path, line_no);
        return -1;
    }
    op[0] = seg[0];
    op[1] = seg[1];
    op[2] = '\0';
    p = seg + 2;
    if (!known_op2(op)) {
        snprintf(err, err_size, "%s:%d: unknown dense op2: %s", path, line_no, op);
        return -1;
    }
    if (strcmp(op, "as") == 0 || strcmp(op, "na") == 0 || strcmp(op, "gu") == 0 ||
        strcmp(op, "jp") == 0 || strcmp(op, "lp") == 0 || strcmp(op, "wh") == 0 ||
        strcmp(op, "dw") == 0 || strcmp(op, "fe") == 0 || strcmp(op, "fo") == 0) {
        return dense_emit_direct_op2(seg, op, cat, out, out_sz, path, line_no, err, err_size);
    }
    if (strcmp(op, "fc") == 0) {
        char dense_line[FGIR_MAX_LINE + 8];
        FgirInstr call;
        int call_count = 0;
        int rc;
        if (snprintf(dense_line, sizeof dense_line, "&%s", seg) >= (int)sizeof dense_line) {
            snprintf(err, err_size, "%s:%d: dense function call too long", path, line_no);
            return -1;
        }
        rc = flat_fb_dense_parse_func_call_line(dense_line, cat, &call, 1, &call_count,
                                                path, line_no, err, err_size);
        if (rc != 1 || call_count != 1) {
            if (rc == 0) snprintf(err, err_size, "%s:%d: malformed dense function call", path, line_no);
            return -1;
        }
        if (snprintf(out, out_sz, "%s(%s) -> %s", call.func_name,
                     call.func_args, call.func_ret) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded function call too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "ok") == 0) {
        snprintf(out, out_sz, "OK");
        return 0;
    }
    if (strcmp(op, "fl") == 0) {
        snprintf(out, out_sz, "FAIL");
        return 0;
    }
    if (strcmp(op, "nx") == 0) {
        snprintf(out, out_sz, "next");
        return 0;
    }
    if (strcmp(op, "rt") == 0) {
        snprintf(out, out_sz, "return");
        return 0;
    }
    if (strcmp(op, "fr") == 0 || strcmp(op, "fz") == 0) {
        char slot_ref[64];
        char slot[64];
        size_t n;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n == 0 || n >= sizeof slot_ref) {
            snprintf(err, err_size, "%s:%d: %s requires a slot reference sN",
                     path, line_no, op);
            return -1;
        }
        memcpy(slot_ref, p, n);
        slot_ref[n] = '\0';
        if (strpbrk(slot_ref, " \t(),->") != NULL ||
            resolve_slot_lhs(slot_ref, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) {
            return -1;
        }
        if (snprintf(out, out_sz, "%s(%s)", strcmp(op, "fr") == 0 ? "free" : "freeze", slot) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: lifecycle instruction too long", path, line_no);
            return -1;
        }
        return 0;
    }
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (strcmp(op, "ca") == 0) {
        char target[FGIR_MAX_LABEL];
        size_t n;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || p[0] != '#' || n >= sizeof target) {
            snprintf(err, err_size, "%s:%d: ca requires an explicit #block target", path, line_no);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL) {
            snprintf(err, err_size, "%s:%d: ca currently accepts only an explicit #block target", path, line_no);
            return -1;
        }
        if (snprintf(out, out_sz, "call %s", target) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded call too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "pn") == 0 || strcmp(op, "px") == 0) {
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (*p != '\0') {
            snprintf(err, err_size, "%s:%d: %s takes no operand", path, line_no, op);
            return -1;
        }
        snprintf(out, out_sz, "%s", strcmp(op, "pn") == 0 ? "PANIC" : "panicReset()");
        return 0;
    }
    if (strcmp(op, "pr") == 0 || strcmp(op, "pl") == 0) {
        char slot_ref[64];
        char slot[64];
        size_t n;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n == 0 || n >= sizeof slot_ref) {
            snprintf(err, err_size, "%s:%d: %s requires a slot reference sN", path, line_no, op);
            return -1;
        }
        memcpy(slot_ref, p, n);
        slot_ref[n] = '\0';
        if (strpbrk(slot_ref, " \t(),->") != NULL ||
            resolve_slot_lhs(slot_ref, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) {
            return -1;
        }
        if (snprintf(out, out_sz, "%s() -> %s",
                     strcmp(op, "pr") == 0 ? "panicReason" : "panicLoc", slot) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: panic binding too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "cb") == 0) {
        char operand_tok[FGIR_MAX_LINE];
        char operand[FGIR_MAX_LINE];
        char bind_tok[64];
        char bind[64];
        char *arrow;
        size_t n;
        arrow = strstr(p, "->");
        bind_tok[0] = '\0';
        if (arrow) {
            char *bp = arrow + 2;
            *arrow = '\0';
            while (*bp && flat_ascii_is_space((unsigned char)*bp)) bp++;
            n = strlen(bp);
            while (n > 0 && flat_ascii_is_space((unsigned char)bp[n - 1])) n--;
            if (n == 0 || n >= sizeof bind_tok) {
                snprintf(err, err_size, "%s:%d: cb result binding requires sN", path, line_no);
                return -1;
            }
            memcpy(bind_tok, bp, n); bind_tok[n] = '\0';
            if (strpbrk(bind_tok, " \t(),->") != NULL ||
                resolve_slot_lhs(bind_tok, cat, bind, sizeof bind, path, line_no, err, err_size) != 0)
                return -1;
        }
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n == 0 || n >= sizeof operand_tok) {
            snprintf(err, err_size, "%s:%d: cb requires one block-id operand", path, line_no);
            return -1;
        }
        memcpy(operand_tok, p, n); operand_tok[n] = '\0';
        if (strpbrk(operand_tok, " \t(),") != NULL ||
            resolve_operand_text(operand_tok, cat, operand, sizeof operand, path, line_no, err, err_size) != 0)
            return -1;
        if (bind_tok[0]) {
            if (snprintf(out, out_sz, "call block %s -> %s", operand, bind) >= (int)out_sz) {
                snprintf(err, err_size, "%s:%d: expanded call block too long", path, line_no);
                return -1;
            }
        } else if (snprintf(out, out_sz, "call block %s", operand) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded call block too long", path, line_no);
            return -1;
        }
        return 0;
    }
    snprintf(err, err_size, "%s:%d: unhandled op2: %s", path, line_no, op);
    return -1;
}

static int dense_emit_direct_op2(char *seg, const char *op, const FlatFbDenseCatalog *cat,
                                 char *out, size_t out_sz, const char *path, int line_no,
                                 char *err, size_t err_size) {
    char *p;
    char native[128];
    char args[16][FGIR_MAX_LINE];
    int arg_count = 0;
    char bind[64];
    char lhs[64];
    char rhs[FGIR_MAX_LINE];
    size_t pos = 0;

    if (strcmp(op, "fe") == 0 || strcmp(op, "fo") == 0) {
        char source_tok[FGIR_MAX_LINE], source[FGIR_MAX_LINE];
        char item_tok[64], item[64], target[FGIR_MAX_LABEL];
        char *q;
        size_t n;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        q = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - q);
        if (!n || n >= sizeof source_tok) {
            snprintf(err, err_size, "%s:%d: %s requires source, item slot, and #block target", path,
                     line_no, op);
            return -1;
        }
        memcpy(source_tok, q, n);
        source_tok[n] = '\0';
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        q = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - q);
        if (!n || n >= sizeof item_tok) {
            snprintf(err, err_size, "%s:%d: %s requires an item slot reference sN", path, line_no,
                     op);
            return -1;
        }
        memcpy(item_tok, q, n);
        item_tok[n] = '\0';
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || n >= sizeof target || p[0] != '#') {
            snprintf(err, err_size, "%s:%d: %s requires an explicit #block target", path, line_no,
                     op);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL ||
            resolve_operand_text(source_tok, cat, source, sizeof source, path, line_no, err,
                                 err_size) != 0 ||
            resolve_slot_lhs(item_tok, cat, item, sizeof item, path, line_no, err, err_size) != 0) {
            return -1;
        }
        if (snprintf(out, out_sz, "%s(%s, %s, '%s')",
                     strcmp(op, "fe") == 0 ? "foreach" : "for", source, item, target) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded %s instruction too long", path, line_no, op);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "lp") == 0) {
        char target[FGIR_MAX_LABEL];
        size_t n;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || p[0] != '#' || n >= sizeof target) {
            snprintf(err, err_size, "%s:%d: lp requires an explicit #block target", path, line_no);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL) {
            snprintf(err, err_size, "%s:%d: lp accepts only an explicit #block target", path,
                     line_no);
            return -1;
        }
        if (snprintf(out, out_sz, "loop('%s')", target) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded loop too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "wh") == 0 || strcmp(op, "dw") == 0) {
        char cond_tok[FGIR_MAX_LINE], cond[FGIR_MAX_LINE];
        char target[FGIR_MAX_LABEL];
        char *q;
        size_t n;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        q = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - q);
        if (!n || n >= sizeof cond_tok) {
            snprintf(err, err_size, "%s:%d: %s requires condition operand and #block target", path,
                     line_no, op);
            return -1;
        }
        memcpy(cond_tok, q, n);
        cond_tok[n] = '\0';
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || n >= sizeof target || p[0] != '#') {
            snprintf(err, err_size, "%s:%d: %s requires an explicit #block target", path, line_no,
                     op);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL ||
            resolve_operand_text(cond_tok, cat, cond, sizeof cond, path, line_no, err, err_size) !=
                0) {
            return -1;
        }
        if (snprintf(out, out_sz, "%s(%s, '%s')", strcmp(op, "wh") == 0 ? "while" : "dowhile", cond,
                     target) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded conditional loop too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "jp") == 0) {
        char target[FGIR_MAX_LABEL];
        size_t n;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || p[0] != '#' || n >= sizeof target) {
            snprintf(err, err_size, "%s:%d: jp requires an explicit #block target", path, line_no);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL) {
            snprintf(err, err_size, "%s:%d: jp accepts only an explicit #block target", path,
                     line_no);
            return -1;
        }
        if (snprintf(out, out_sz, "jump %s", target) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded jump too long", path, line_no);
            return -1;
        }
        return 0;
    }
    if (strcmp(op, "gu") == 0) {
        char left_tok[FGIR_MAX_LINE], right_tok[FGIR_MAX_LINE];
        char left[FGIR_MAX_LINE], right[FGIR_MAX_LINE], cmp[4];
        char *a, *b, *c;
        size_t n;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        a = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - a);
        if (!n || n >= sizeof left_tok) {
            goto invalid_guard;
        }
        memcpy(left_tok, a, n);
        left_tok[n] = '\0';
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        b = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - b);
        if (!n || n >= sizeof cmp) {
            goto invalid_guard;
        }
        memcpy(cmp, b, n);
        cmp[n] = '\0';
        if (strcmp(cmp, "==") && strcmp(cmp, "!=") && strcmp(cmp, "<") && strcmp(cmp, ">") &&
            strcmp(cmp, "<=") && strcmp(cmp, ">=")) {
            goto invalid_guard;
        }
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        c = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) p++;
        n = (size_t)(p - c);
        if (!n || n >= sizeof right_tok) {
            goto invalid_guard;
        }
        memcpy(right_tok, c, n);
        right_tok[n] = '\0';
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (*p) {
            goto invalid_guard;
        }
        if (resolve_operand_text(left_tok, cat, left, sizeof left, path, line_no, err, err_size) !=
                0 ||
            resolve_operand_text(right_tok, cat, right, sizeof right, path, line_no, err, err_size) !=
                0) {
            return -1;
        }
        if (snprintf(out, out_sz, "%s %s %s", left, cmp, right) >= (int)out_sz) {
            snprintf(err, err_size, "%s:%d: expanded guard too long", path, line_no);
            return -1;
        }
        return 0;
    invalid_guard:
        snprintf(err, err_size, "%s:%d: gu requires two operands and a comparison operator", path,
                 line_no);
        return -1;
    }
    if (strcmp(op, "as") == 0) {
        char *tok_start;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        tok_start = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
        if (resolve_slot_lhs(tok_start, cat, lhs, sizeof lhs, path, line_no, err, err_size) != 0) {
            return -1;
        }
        while (*p && flat_ascii_is_space((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            snprintf(err, err_size, "%s:%d: as requires rhs operand", path, line_no);
            return -1;
        }
        if (resolve_operand_text(p, cat, rhs, sizeof rhs, path, line_no, err, err_size) != 0) {
            return -1;
        }
        snprintf(out, out_sz, "%s = %s", lhs, rhs);
        return 0;
    }
    if (strcmp(op, "na") == 0) {
        char *nat_start;
        char *tok_start;

        p = seg + 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        nat_start = p;
        while (*p && !flat_ascii_is_space((unsigned char)*p)) {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
        if (resolve_native_name(nat_start, cat, native, sizeof native, path, line_no, err,
                                err_size) != 0) {
            return -1;
        }
        bind[0] = '\0';
        while (*p) {
            while (*p && flat_ascii_is_space((unsigned char)*p)) {
                p++;
            }
            if (*p == '\0') {
                break;
            }
            if (p[0] == '-' && p[1] == '>') {
                p += 2;
                while (*p && flat_ascii_is_space((unsigned char)*p)) {
                    p++;
                }
                tok_start = p;
                while (*p && !flat_ascii_is_space((unsigned char)*p)) {
                    p++;
                }
                if (*p) {
                    *p++ = '\0';
                }
                if (resolve_slot_lhs(tok_start, cat, bind, sizeof bind, path, line_no, err,
                                     err_size) != 0) {
                    return -1;
                }
                while (*p && flat_ascii_is_space((unsigned char)*p)) {
                    p++;
                }
                if (*p != '\0') {
                    snprintf(err, err_size, "%s:%d: unexpected tokens after -> bind", path,
                             line_no);
                    return -1;
                }
                break;
            }
            if (arg_count >= (int)(sizeof args / sizeof args[0])) {
                snprintf(err, err_size, "%s:%d: too many native arguments", path, line_no);
                return -1;
            }
            tok_start = p;
            while (*p && !flat_ascii_is_space((unsigned char)*p)) {
                p++;
            }
            if (*p) {
                *p++ = '\0';
            }
            if (resolve_operand_text(tok_start, cat, args[arg_count], sizeof args[arg_count], path,
                                     line_no, err, err_size) != 0) {
                return -1;
            }
            arg_count++;
        }
        pos += (size_t)snprintf(out + pos, out_sz - pos, "%s(", native);
        for (int i = 0; i < arg_count; i++) {
            if (i > 0) {
                pos += (size_t)snprintf(out + pos, out_sz - pos, ", ");
            }
            if (pos >= out_sz) {
                snprintf(err, err_size, "%s:%d: expanded line too long", path, line_no);
                return -1;
            }
            pos += (size_t)snprintf(out + pos, out_sz - pos, "%s", args[i]);
            if (pos >= out_sz) {
                snprintf(err, err_size, "%s:%d: expanded line too long", path, line_no);
                return -1;
            }
        }
        if (pos + 2 >= out_sz) {
            snprintf(err, err_size, "%s:%d: expanded line too long", path, line_no);
            return -1;
        }
        pos += (size_t)snprintf(out + pos, out_sz - pos, ")");
        if (bind[0]) {
            if (pos + 4 + strlen(bind) >= out_sz) {
                snprintf(err, err_size, "%s:%d: expanded line too long", path, line_no);
                return -1;
            }
            snprintf(out + pos, out_sz - pos, " -> %s", bind);
        }
        return 0;
    }
    snprintf(err, err_size, "%s:%d: internal: dense_emit_direct_op2 op %s", path, line_no, op);
    return -1;
}

static int split_top_level_commas(char *payload, char *segments[], int max_seg) {
    char *p = payload;
    int depth = 0;
    int in_s = 0;
    int in_d = 0;
    int count = 0;

    segments[count++] = p;
    while (*p) {
        if (!in_s && !in_d) {
            if (*p == '(') {
                depth++;
            } else if (*p == ')' && depth > 0) {
                depth--;
            } else if (*p == '\'' && !in_d) {
                in_s = 1;
                p++;
                continue;
            } else if (*p == '"' && !in_s) {
                in_d = 1;
                p++;
                continue;
            } else if (*p == ',' && depth == 0) {
                if (count >= max_seg) {
                    return -1;
                }
                *p = '\0';
                segments[count++] = p + 1;
            }
        } else if (in_s) {
            if (*p == '\'' && (p == payload || p[-1] != '\\')) {
                in_s = 0;
            }
        } else if (in_d) {
            if (*p == '"' && (p == payload || p[-1] != '\\')) {
                in_d = 0;
            }
        }
        p++;
    }
    return count;
}

int flat_fb_dense_split_packet(const char *line, char out_lines[][FGIR_MAX_LINE],
                               int max_out, int *out_count, const char *path,
                               int line_no, char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    const char *p = line;
    int count, i;
    if (!line || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
    if (*p != '&') {
        snprintf(err, err_size, "%s:%d: internal: not a dense line", path, line_no);
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
    if (strlen(p) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: dense line too long", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", p);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *seg = segments[i];
        size_t n;
        while (*seg && flat_ascii_is_space((unsigned char)*seg)) seg++;
        n = strlen(seg);
        while (n > 0 && flat_ascii_is_space((unsigned char)seg[n - 1])) seg[--n] = '\0';
        if (n == 0) {
            snprintf(err, err_size, "%s:%d: empty dense segment", path, line_no);
            return -1;
        }
        if (n + 2 >= FGIR_MAX_LINE) {
            snprintf(err, err_size, "%s:%d: dense segment too long", path, line_no);
            return -1;
        }
        if (seg[0] == '&') {
            if (n >= FGIR_MAX_LINE) {
                snprintf(err, err_size, "%s:%d: dense segment too long", path, line_no);
                return -1;
            }
            memcpy(out_lines[i], seg, n + 1);
        } else {
            out_lines[i][0] = '&';
            memcpy(out_lines[i] + 1, seg, n + 1);
        }
    }
    *out_count = count;
    return 0;
}

int flat_fb_dense_expand_line(const char *line, const FlatFbDenseCatalog *cat, char out_lines[][FGIR_MAX_LINE],
                              int max_out, int *out_count, const char *path, int line_no, char *err,
                              size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *payload;
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int seg_count;
    int i;

    if (!line || !cat || !out_lines || !out_count || max_out <= 0) {
        return -1;
    }
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) {
        line++;
    }
    if (*line != '&') {
        snprintf(err, err_size, "%s:%d: internal: not a dense line", path, line_no);
        return -1;
    }
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) {
        line++;
    }
    if (*line == '\0') {
        snprintf(err, err_size, "%s:%d: empty dense packet", path, line_no);
        return -1;
    }
    if (strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: dense line too long", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    payload = buf;
    seg_count = split_top_level_commas(payload, segments, max_out);
    if (seg_count < 0) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    if (seg_count == 0) {
        snprintf(err, err_size, "%s:%d: empty dense packet", path, line_no);
        return -1;
    }
    for (i = 0; i < seg_count; i++) {
        if (*out_count >= max_out) {
            snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
            return -1;
        }
        if (expand_segment(segments[i], cat, out_lines[*out_count], FGIR_MAX_LINE, path, line_no, err,
                           err_size) != 0) {
            return -1;
        }
        (*out_count)++;
    }
    return 0;
}

int flat_fb_dense_parse_assign_line(const char *line, const FlatFbDenseCatalog *cat,
                                    char out_lines[][FGIR_MAX_LINE], int max_out,
                                    int *out_count, const char *path, int line_no,
                                    char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;

    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (p[0] != 'a' || p[1] != 's' ||
            (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) return 0;
        if (dense_emit_direct_op2(p, "as", cat, out_lines[i], FGIR_MAX_LINE, path, line_no, err,
                                  err_size) != 0)
            return -1;
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_native_line(const char *line, const FlatFbDenseCatalog *cat,
                                    char out_lines[][FGIR_MAX_LINE], int max_out,
                                    int *out_count, const char *path, int line_no,
                                    char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;

    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (p[0] != 'n' || p[1] != 'a' ||
            (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) return 0;
        if (dense_emit_direct_op2(p, "na", cat, out_lines[i], FGIR_MAX_LINE, path, line_no, err,
                                  err_size) != 0)
            return -1;
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_guard_line(const char *line, const FlatFbDenseCatalog *cat,
                                   char out_lines[][FGIR_MAX_LINE], int max_out,
                                   int *out_count, const char *path, int line_no,
                                   char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *q = segments[i];
        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        if (q[0] != 'g' || q[1] != 'u' || (q[2] && !flat_ascii_is_space((unsigned char)q[2]))) return 0;
        if (dense_emit_direct_op2(q, "gu", cat, out_lines[i], FGIR_MAX_LINE, path, line_no, err,
                                  err_size) != 0)
            return -1;
    }
    *out_count = count;
    return 1;
}


int flat_fb_dense_populate_structured_packet(const char *line, const FlatFbDenseCatalog *cat,
                                             FgirInstr *instrs, int instr_count,
                                             const char *path, int line_no,
                                             char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !instrs || instr_count < 0 || strlen(line) >= sizeof buf) return -1;
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, FLAT_FB_DENSE_MAX_LINES);
    if (count < 0 || count != instr_count) return -1;
    for (i = 0; i < count; i++) {
        char *segment = segments[i];
        int rc;
        while (*segment && flat_ascii_is_space((unsigned char)*segment)) segment++;
        /* split_packet() preserves the leading '&' on each segment. The
         * structured parser consumes the op2 token itself, without '&'. */
        if (*segment == '&') segment++;
        while (*segment && flat_ascii_is_space((unsigned char)*segment)) segment++;
        rc = flat_fb_dense_populate_structured(segment, cat, &instrs[i],
                                               path, line_no, err, err_size);
        if (rc < 0) return -1;
        /* A legacy literal is deliberately left on the text path. */
    }
    return 0;
}

static int dense_append_text(char *dst, size_t dst_sz, const char *src) {
    size_t used, add;
    if (!dst || !src || dst_sz == 0) return -1;
    used = strlen(dst);
    add = strlen(src);
    if (used + add >= dst_sz) return -1;
    memcpy(dst + used, src, add + 1);
    return 0;
}

static int dense_next_word(char **cursor, char *word, size_t word_sz) {
    char *p = *cursor;
    size_t n;
    while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
    if (!*p) { *cursor = p; return 0; }
    {
        char *q = p;
        while (*q && !flat_ascii_is_space((unsigned char)*q)) q++;
        n = (size_t)(q - p);
        if (n >= word_sz) return -1;
        memcpy(word, p, n); word[n] = '\0';
        *cursor = q;
    }
    return 1;
}

int flat_fb_dense_parse_func_call_line(const char *line, const FlatFbDenseCatalog *cat,
                                       FgirInstr *out_instrs, int max_out, int *out_count,
                                       const char *path, int line_no, char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_instrs || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (!*line || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        char defref[32], fn[FGIR_MAX_FUNC_NAME], word[64];
        char args[FGIR_MAX_LINE] = "", rets[FGIR_MAX_LINE] = "";
        char *semi, *arrow, *tag_section = NULL;
        int argc = 0, retc = 0, wr;
        FgirInstr ins;
        char original_segment[FGIR_MAX_LINE];
        snprintf(original_segment, sizeof original_segment, "%s", p);
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (strncmp(p, "fc", 2) != 0 || (p[2] && !flat_ascii_is_space((unsigned char)p[2]))) return 0;
        p += 2;
        if (dense_next_word(&p, defref, sizeof defref) != 1 ||
            resolve_def_name(defref, cat, fn, sizeof fn, path, line_no, err, err_size) != 0) {
            if (!err[0]) snprintf(err, err_size, "%s:%d: fc requires a function reference dN", path, line_no);
            return -1;
        }
        semi = NULL;
        {
            int depth = 0; char quote = 0; char *q;
            for (q = p; *q; q++) {
                if (!quote && (*q == '\'' || *q == '"')) quote = *q;
                else if (quote && *q == quote) quote = 0;
                else if (!quote && (*q == '(' || *q == '[')) depth++;
                else if (!quote && (*q == ')' || *q == ']') && depth) depth--;
                else if (!quote && depth == 0 && *q == ';') { semi = q; break; }
            }
        }
        /*
         * Dense function-call order mirrors ordinary FlatL call syntax:
         *   &fc dN arg...; tag-expression -> result...
         * The tag section is optional; when present, the result arrow must
         * follow it. Without a tag section, the arrow follows the arguments.
         */
        if (semi) {
            *semi = '\0';
            tag_section = semi + 1;
            arrow = strstr(tag_section, "->");
        } else {
            arrow = strstr(p, "->");
        }
        if (arrow) { *arrow = '\0'; arrow += 2; }
        memset(&ins, 0, sizeof ins);
        ins.kind = FGIR_FUNC_CALL;
        ins.func_resolved_index = -1;
        snprintf(ins.func_name, sizeof ins.func_name, "%s", fn);
        while ((wr = dense_next_word(&p, word, sizeof word)) > 0) {
            char slot[64];
            if (argc >= FGIR_MAX_FUNC_PARAMS || resolve_slot_lhs(word, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) return -1;
            if ((argc && dense_append_text(args, sizeof args, ",") != 0) ||
                dense_append_text(args, sizeof args, slot) != 0) {
                snprintf(err, err_size, "%s:%d: function argument list too long", path, line_no);
                return -1;
            }
            argc++;
        }
        if (wr < 0) { snprintf(err, err_size, "%s:%d: function argument token too long", path, line_no); return -1; }
        if (arrow) {
            while ((wr = dense_next_word(&arrow, word, sizeof word)) > 0) {
                char slot[64];
                if (retc >= FGIR_MAX_FUNC_RETURNS || resolve_slot_lhs(word, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) return -1;
                snprintf(ins.func_rets[retc], sizeof ins.func_rets[retc], "%s", slot);
                if ((retc && dense_append_text(rets, sizeof rets, ",") != 0) ||
                    dense_append_text(rets, sizeof rets, slot) != 0) {
                    snprintf(err, err_size, "%s:%d: function result list too long", path, line_no);
                    return -1;
                }
                retc++;
            }
            if (wr < 0 || retc == 0) { snprintf(err, err_size, "%s:%d: fc -> requires one or more result slots", path, line_no); return -1; }
        } else {
            snprintf(err, err_size, "%s:%d: fc requires -> result slot(s)", path, line_no); return -1;
        }
        if (tag_section) {
            char tag_expr[FGIR_MAX_LINE];
            char tag_slot[64];
            char *tag_end;
            while (*tag_section && flat_ascii_is_space((unsigned char)*tag_section)) tag_section++;
            if (!*tag_section || strlen(tag_section) >= sizeof tag_expr) {
                snprintf(err, err_size, "%s:%d: empty or oversized function tag expression", path, line_no); return -1;
            }
            snprintf(tag_expr, sizeof tag_expr, "%s", tag_section);
            tag_end = tag_expr + strlen(tag_expr);
            while (tag_end > tag_expr && flat_ascii_is_space((unsigned char)tag_end[-1])) *--tag_end = '\0';
            /*
             * A bare sN in the tag section is a dense slot reference, just like
             * function arguments and return bindings. Resolve it to the source
             * variable name before the normal post-link tag resolver sees it.
             * Other expressions remain source expressions for runtime evaluation.
             */
            if (tag_expr[0] == 's' && tag_expr[1] >= '0' && tag_expr[1] <= '9' &&
                strpbrk(tag_expr, " \\t+-*/()[]") == NULL) {
                if (resolve_slot_lhs(tag_expr, cat, tag_slot, sizeof tag_slot,
                                      path, line_no, err, err_size) != 0) return -1;
                snprintf(tag_expr, sizeof tag_expr, "%s", tag_slot);
            }
            if (snprintf(ins.func_args, sizeof ins.func_args, "%s ; %s", args, tag_expr) >= (int)sizeof ins.func_args) {
                snprintf(err, err_size, "%s:%d: function arguments/tag too long", path, line_no); return -1;
            }
        } else {
            snprintf(ins.func_args, sizeof ins.func_args, "%s", args);
        }
        snprintf(ins.func_ret, sizeof ins.func_ret, "%s", rets);
        ins.func_ret_count = retc;
        snprintf(ins.text, sizeof ins.text, "%s", original_segment);
        out_instrs[i] = ins;
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_call_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], int max_out,
                                  int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        char target[FGIR_MAX_LABEL];
        size_t n;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (p[0] != 'c' || p[1] != 'a' ||
            (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) return 0;
        p += 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n < 2 || p[0] != '#' || n >= sizeof target) {
            snprintf(err, err_size, "%s:%d: ca requires an explicit #block target", path, line_no);
            return -1;
        }
        memcpy(target, p, n);
        target[n] = '\0';
        if (strpbrk(target, " \t(),->") != NULL) {
            snprintf(err, err_size, "%s:%d: ca currently accepts only an explicit #block target", path, line_no);
            return -1;
        }
        if (snprintf(out_lines[i], FGIR_MAX_LINE, "call %s", target) >= FGIR_MAX_LINE) {
            snprintf(err, err_size, "%s:%d: expanded call too long", path, line_no);
            return -1;
        }
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_call_block_line(const char *line, const FlatFbDenseCatalog *cat,
                                        char out_lines[][FGIR_MAX_LINE], int max_out,
                                        int *out_count, const char *path, int line_no,
                                        char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        char *arrow;
        char operand_tok[FGIR_MAX_LINE], operand[FGIR_MAX_LINE];
        char bind_tok[64], bind[64];
        size_t n;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        if (p[0] != 'c' || p[1] != 'b' ||
            (p[2] != '\0' && !flat_ascii_is_space((unsigned char)p[2]))) return 0;
        p += 2;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        arrow = strstr(p, "->");
        bind_tok[0] = '\0';
        if (arrow) {
            char *bp = arrow + 2;
            *arrow = '\0';
            while (*bp && flat_ascii_is_space((unsigned char)*bp)) bp++;
            n = strlen(bp);
            while (n > 0 && flat_ascii_is_space((unsigned char)bp[n - 1])) n--;
            if (n == 0 || n >= sizeof bind_tok) {
                snprintf(err, err_size, "%s:%d: cb result binding requires sN", path, line_no);
                return -1;
            }
            memcpy(bind_tok, bp, n); bind_tok[n] = '\0';
            if (strpbrk(bind_tok, " \t(),->") != NULL ||
                resolve_slot_lhs(bind_tok, cat, bind, sizeof bind, path, line_no, err, err_size) != 0)
                return -1;
        }
        n = strlen(p);
        while (n > 0 && flat_ascii_is_space((unsigned char)p[n - 1])) n--;
        if (n == 0 || n >= sizeof operand_tok) {
            snprintf(err, err_size, "%s:%d: cb requires one block-id operand", path, line_no);
            return -1;
        }
        memcpy(operand_tok, p, n); operand_tok[n] = '\0';
        if (strpbrk(operand_tok, " \t(),") != NULL ||
            resolve_operand_text(operand_tok, cat, operand, sizeof operand, path, line_no, err, err_size) != 0)
            return -1;
        if (bind_tok[0]) {
            if (snprintf(out_lines[i], FGIR_MAX_LINE, "call block %s -> %s", operand, bind) >= FGIR_MAX_LINE) {
                snprintf(err, err_size, "%s:%d: dense call block too long", path, line_no);
                return -1;
            }
        } else if (snprintf(out_lines[i], FGIR_MAX_LINE, "call block %s", operand) >= FGIR_MAX_LINE) {
            snprintf(err, err_size, "%s:%d: dense call block too long", path, line_no);
            return -1;
        }
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_jump_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], int max_out,
                                  int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_lines || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *q = segments[i];
        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        if (q[0] != 'j' || q[1] != 'p' || (q[2] && !flat_ascii_is_space((unsigned char)q[2]))) return 0;
        if (dense_emit_direct_op2(q, "jp", cat, out_lines[i], FGIR_MAX_LINE, path, line_no, err,
                                  err_size) != 0)
            return -1;
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_loop_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                  int max_out, int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;
    if (!line || !cat || !out_lines || !kinds || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *q = segments[i];
        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        if (!((q[0] == 'l' && q[1] == 'p') || (q[0] == 'w' && q[1] == 'h') ||
              (q[0] == 'd' && q[1] == 'w') || (q[0] == 'f' && q[1] == 'e') ||
              (q[0] == 'f' && q[1] == 'o')) ||
            (q[2] && !flat_ascii_is_space((unsigned char)q[2]))) return 0;
        {
            char loop_op[3];

            loop_op[0] = q[0];
            loop_op[1] = q[1];
            loop_op[2] = '\0';
            if (dense_emit_direct_op2(q, loop_op, cat, out_lines[i], FGIR_MAX_LINE, path, line_no,
                                      err, err_size) != 0)
                return -1;
        }
        kinds[i] = q[0] == 'w' ? FGIR_WHILE :
                   (q[0] == 'd' ? FGIR_DOWHILE :
                    (q[0] == 'f' && q[1] == 'e' ? FGIR_FOREACH :
                     (q[0] == 'f' && q[1] == 'o' ? FGIR_FOR : FGIR_LOOP)));
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_lifecycle_line(const char *line, const FlatFbDenseCatalog *cat,
                                       char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                       int max_out, int *out_count, const char *path, int line_no,
                                       char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;

    if (!line || !cat || !out_lines || !kinds || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *q = segments[i];
        char *arg;
        char slot_ref[64];
        char slot[64];
        size_t n;
        int is_free;

        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        if ((q[0] != 'f' || (q[1] != 'r' && q[1] != 'z')) ||
            (q[2] != '\0' && !flat_ascii_is_space((unsigned char)q[2]))) return 0;
        is_free = q[1] == 'r';
        arg = q + 2;
        while (*arg && flat_ascii_is_space((unsigned char)*arg)) arg++;
        n = strlen(arg);
        while (n > 0 && flat_ascii_is_space((unsigned char)arg[n - 1])) n--;
        if (n == 0 || n >= sizeof slot_ref) {
            snprintf(err, err_size, "%s:%d: %s requires a slot reference sN",
                     path, line_no, is_free ? "fr" : "fz");
            return -1;
        }
        memcpy(slot_ref, arg, n);
        slot_ref[n] = '\0';
        if (strpbrk(slot_ref, " \t(),->") != NULL ||
            resolve_slot_lhs(slot_ref, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) {
            return -1;
        }
        if (snprintf(out_lines[i], FGIR_MAX_LINE, "%s(%s)", is_free ? "free" : "freeze", slot) >= FGIR_MAX_LINE) {
            snprintf(err, err_size, "%s:%d: lifecycle instruction too long", path, line_no);
            return -1;
        }
        kinds[i] = is_free ? FGIR_FREE : FGIR_FREEZE;
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_panic_line(const char *line, const FlatFbDenseCatalog *cat,
                                   char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                   int max_out, int *out_count, const char *path, int line_no,
                                   char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;

    if (!line || !cat || !out_lines || !kinds || !out_count || max_out <= 0) return -1;
    *out_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_out);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *q = segments[i];
        char *arg;
        char slot_ref[64];
        char slot[64];
        size_t n;
        int op_len;

        while (*q && flat_ascii_is_space((unsigned char)*q)) q++;
        if ((q[0] != 'p' || (q[1] != 'x' && q[1] != 'r' && q[1] != 'l' && q[1] != 'n')) ||
            (q[2] != '\0' && !flat_ascii_is_space((unsigned char)q[2]))) return 0;
        op_len = 2;
        arg = q + op_len;
        while (*arg && flat_ascii_is_space((unsigned char)*arg)) arg++;
        if (q[1] == 'n') {
            if (*arg != '\0') {
                snprintf(err, err_size, "%s:%d: pn takes no operand", path, line_no);
                return -1;
            }
            snprintf(out_lines[i], FGIR_MAX_LINE, "PANIC");
            kinds[i] = FGIR_RAISE_PANIC;
            continue;
        }
        if (q[1] == 'x') {
            if (*arg != '\0') {
                snprintf(err, err_size, "%s:%d: px takes no operand", path, line_no);
                return -1;
            }
            snprintf(out_lines[i], FGIR_MAX_LINE, "panicReset()");
            kinds[i] = FGIR_PANIC_RESET;
            continue;
        }
        n = strlen(arg);
        while (n > 0 && flat_ascii_is_space((unsigned char)arg[n - 1])) n--;
        if (n == 0 || n >= sizeof slot_ref) {
            snprintf(err, err_size, "%s:%d: %s requires a slot reference sN",
                     path, line_no, q[1] == 'r' ? "pr" : "pl");
            return -1;
        }
        memcpy(slot_ref, arg, n);
        slot_ref[n] = '\0';
        if (strpbrk(slot_ref, " \t(),->") != NULL ||
            resolve_slot_lhs(slot_ref, cat, slot, sizeof slot, path, line_no, err, err_size) != 0) {
            return -1;
        }
        if (q[1] == 'r') {
            if (snprintf(out_lines[i], FGIR_MAX_LINE, "panicReason() -> %s", slot) >= FGIR_MAX_LINE) {
                snprintf(err, err_size, "%s:%d: panicReason binding too long", path, line_no);
                return -1;
            }
            kinds[i] = FGIR_PANIC_REASON;
        } else {
            if (snprintf(out_lines[i], FGIR_MAX_LINE, "panicLoc() -> %s", slot) >= FGIR_MAX_LINE) {
                snprintf(err, err_size, "%s:%d: panicLoc binding too long", path, line_no);
                return -1;
            }
            kinds[i] = FGIR_PANIC_LOC;
        }
    }
    *out_count = count;
    return 1;
}

int flat_fb_dense_parse_terminal_line(const char *line, FgirInstrKind *kinds, int max_kinds,
                                      int *kind_count, const char *path, int line_no,
                                      char *err, size_t err_size) {
    char buf[FGIR_MAX_LINE + 8];
    char *segments[FLAT_FB_DENSE_MAX_LINES];
    int count, i;

    if (!line || !kinds || !kind_count || max_kinds <= 0) return -1;
    *kind_count = 0;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line != '&') return 0;
    line++;
    while (*line && flat_ascii_is_space((unsigned char)*line)) line++;
    if (*line == '\0' || strlen(line) >= sizeof buf) {
        snprintf(err, err_size, "%s:%d: empty or oversized dense packet", path, line_no);
        return -1;
    }
    snprintf(buf, sizeof buf, "%s", line);
    count = split_top_level_commas(buf, segments, max_kinds);
    if (count < 0 || count > FLAT_FB_DENSE_MAX_LINES) {
        snprintf(err, err_size, "%s:%d: too many dense segments", path, line_no);
        return -1;
    }
    for (i = 0; i < count; i++) {
        char *p = segments[i];
        char *end;
        while (*p && flat_ascii_is_space((unsigned char)*p)) p++;
        end = p;
        while (*end && !flat_ascii_is_space((unsigned char)*end)) end++;
        if (end - p != 2) return 0;
        if (*end) {
            *end++ = '\0';
            while (*end && flat_ascii_is_space((unsigned char)*end)) end++;
            if (*end) return 0;
        }
        if (strcmp(p, "ok") == 0) kinds[i] = FGIR_OK;
        else if (strcmp(p, "fl") == 0) kinds[i] = FGIR_FAIL;
        else if (strcmp(p, "nx") == 0) kinds[i] = FGIR_NEXT;
        else if (strcmp(p, "rt") == 0) kinds[i] = FGIR_RETURN;
        else return 0;
    }
    *kind_count = count;
    return 1;
}
