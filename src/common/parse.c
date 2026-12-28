#include "fgir.h"
#include "fb_version.h"
#include "flat_ascii.h"
#include "flat_value.h"
#include "flat_func.h"
#include "flat_func_tag.h"
#include "flat_line_label.h"
#include "flat_guard.h"
#include "flat_link.h"
#include "flat_native.h"
#include "flat_str.h"
#include "flat_schema.h"
#include "flat_jump_block.h"
#include "flat_block_attr.h"
#include "flat_fb_dense.h"
#include "flat_runtime_limits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s) {
    while (*s && flat_ascii_is_space((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    char *e = s + strlen(s) - 1;
    while (e > s && flat_ascii_is_space((unsigned char)*e)) {
        *e-- = '\0';
    }
    return s;
}

static int line_starts_with(const char *p, const char *prefix) {
    return strncmp(p, prefix, strlen(prefix)) == 0;
}


static int line_indent_width(const char *line) {
    int width = 0;
    while (line && (*line == ' ' || *line == '\t')) {
        width += (*line == '\t') ? 4 : 1;
        line++;
    }
    return width;
}

typedef struct {
    int parent_block;
    int body_indent;
    int block_index;
    int terminate_on_end;
    int require_panic_terminal;
} LocalBlockFrame;

static int append_local_block_terminator(FgirProgram *out, int block_index,
                                         const char *path, int line_no,
                                         char *err, size_t err_size) {
    FgirBlock *b;
    FgirInstr *ins;
    if (block_index < 0 || block_index >= out->block_count) return -1;
    b = &out->blocks[block_index];
    if (b->instr_count > 0) {
        FgirInstrKind last = b->instr[b->instr_count - 1].kind;
        if (last == FGIR_OK || last == FGIR_FAIL || last == FGIR_RETURN ||
            last == FGIR_NEXT || last == FGIR_JUMP || last == FGIR_RAISE_PANIC) {
            return 0;
        }
    }
    if (b->instr_count >= FGIR_MAX_INSTR) {
        snprintf(err, err_size, "%s:%d: too many instructions in local handler", path, line_no);
        return -1;
    }
    if (flat_fgir_reserve_instr(b, (size_t)b->instr_count + 1u) != 0) {
        snprintf(err, err_size, "%s:%d: out of memory while growing FGIR instructions", path, line_no);
        return -1;
    }
    ins = &b->instr[b->instr_count];
    memset(ins, 0, sizeof *ins);
    ins->kind = FGIR_OK;
    ins->index = b->instr_count + 1;
    snprintf(ins->text, sizeof ins->text, "OK");
    b->instr_count++;
    return 0;
}

static int validate_local_panic_terminal(const FgirProgram *out, int block_index,
                                         const char *path, int line_no,
                                         char *err, size_t err_size) {
    const FgirBlock *b;
    FgirInstrKind last;
    if (block_index < 0 || block_index >= out->block_count) return -1;
    b = &out->blocks[block_index];
    last = b->instr_count ? b->instr[b->instr_count - 1].kind : FGIR_RETURN;
    if (last == FGIR_OK || last == FGIR_FAIL || last == FGIR_JUMP) return 0;
    snprintf(err, err_size, "%s:%d: local panic handler \"%s\" must end with OK, FAIL, or jump",
             path, line_no, b->label);
    return -1;
}

static void replace_local_token(char *text, const char *label) {
    char *p = strstr(text, "#:");
    if (!p || !label) return;
    {
        char tail[FGIR_MAX_LINE];
        snprintf(tail, sizeof tail, "%s", p + 2);
        snprintf(p, FGIR_MAX_LINE - (size_t)(p - text), "%s%s", label, tail);
    }
}

static int block_label_exists(const FgirProgram *out, const char *label) {
    int i;
    for (i = 0; i < out->block_count; i++) {
        if (strcmp(out->blocks[i].label, label) == 0) return 1;
    }
    return 0;
}

static int append_local_block(FgirProgram *out, const char *label, int *index,
                              const char *path, int line_no, char *err, size_t err_size) {
    if (out->block_count >= FGIR_MAX_BLOCKS) {
        snprintf(err, err_size, "%s:%d: too many blocks (including local blocks)", path, line_no);
        return -1;
    }
    if (flat_fgir_reserve_blocks(out, (size_t)out->block_count + 1u) != 0) {
        snprintf(err, err_size, "%s:%d: out of memory while growing FGIR blocks", path, line_no);
        return -1;
    }
    *index = out->block_count++;
    memset(&out->blocks[*index], 0, sizeof out->blocks[*index]);
    out->blocks[*index].jump_block_max_override = -1;
    out->blocks[*index].dense_unit_index = 0;
    snprintf(out->blocks[*index].label, sizeof out->blocks[*index].label, "%s", label);
    return 0;
}

static int line_is_block_comment_open(const char *p) {
    return line_starts_with(p, "--<");
}

static int line_is_block_comment_close(const char *p) {
    return line_starts_with(p, "-->");
}

static int line_is_line_comment(const char *p) {
    /* `#name` is a block label; `# comment` is a line comment. */
    return (line_starts_with(p, "--") && !line_is_block_comment_open(p)) ||
           (p && p[0] == '#' && (p[1] == ' ' || p[1] == '\t'));
}

static int parse_schema_missing_colon_err(const char *path, int line_no, const char *line,
                                        char *err, size_t err_size) {
    char sname[FLAT_SCHEMA_NAME_MAX + 1];

    if (!flat_schema_header_missing_colon(line, sname, sizeof sname)) {
        return 0;
    }
    snprintf(err, err_size, "%s:%d: expected ':' after schema <%s>", path, line_no, sname);
    return 1;
}

static int try_begin_schema(FgirProgram *out, const char *path, int line_no, const char *line,
                            int *schema_cur, char *err, size_t err_size) {
    char sname[FLAT_SCHEMA_NAME_MAX + 1];

    if (flat_schema_parse_header_line(line, sname, sizeof sname) == 0) {
        if (out->schema_count >= FGIR_SCHEMA_MAX) {
            snprintf(err, err_size, "%s:%d: too many schemas", path, line_no);
            return -1;
        }
        if (flat_fgir_reserve_schemas(out, (size_t)out->schema_count + 1u) != 0) {
            snprintf(err, err_size, "%s:%d: out of memory while growing FGIR schemas", path,
                     line_no);
            return -1;
        }
        *schema_cur = out->schema_count;
        memset(&out->schemas[*schema_cur], 0, sizeof out->schemas[*schema_cur]);
        snprintf(out->schemas[*schema_cur].name, sizeof out->schemas[*schema_cur].name, "%s", sname);
        out->schema_count++;
        return 1;
    }
    if (parse_schema_missing_colon_err(path, line_no, line, err, err_size)) {
        return -1;
    }
    return 0;
}

static int starts_with_kw(const char *s, const char *kw) {
    size_t n = strlen(kw);
    return strncmp(s, kw, n) == 0 &&
           (s[n] == '\0' || flat_ascii_is_space((unsigned char)s[n]) || s[n] == '(');
}

int flat_parse_free_varname(const char *line, char *var_out, size_t var_sz) {
    const char *p;
    const char *start;
    const char *end;

    if (!line || !var_out || var_sz == 0) {
        return -1;
    }
    if (!starts_with_kw(line, "free")) {
        return -1;
    }
    p = line + 4;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '(') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    start = p;
    while (*p && (flat_ascii_is_alnum((unsigned char)*p) || *p == '_' || *p == '-')) {
        p++;
    }
    end = p;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != ')' || end == start) {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0') {
        return -1;
    }
    snprintf(var_out, var_sz, "%.*s", (int)(end - start), start);
    if (strcmp(var_out, "null") == 0 || strcmp(var_out, "true") == 0 || strcmp(var_out, "false") == 0) {
        return -1;
    }
    return 0;
}

int flat_parse_freeze_varname(const char *line, char *var_out, size_t var_sz) {
    const char *p;
    const char *start;
    const char *end;

    if (!line || !var_out || var_sz == 0) {
        return -1;
    }
    if (!starts_with_kw(line, "freeze")) {
        return -1;
    }
    p = line + 6;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '(') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    start = p;
    while (*p && (flat_ascii_is_alnum((unsigned char)*p) || *p == '_' || *p == '-')) {
        p++;
    }
    end = p;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != ')' || end == start) {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0') {
        return -1;
    }
    snprintf(var_out, var_sz, "%.*s", (int)(end - start), start);
    if (strcmp(var_out, "null") == 0 || strcmp(var_out, "true") == 0 || strcmp(var_out, "false") == 0) {
        return -1;
    }
    return 0;
}

int flat_parse_panic_reset_line(const char *line) {
    const char *p;

    if (!line) {
        return -1;
    }
    if (strncmp(line, "panicReset", 10) != 0) {
        return -1;
    }
    p = line + 10;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '(') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != ')') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    return (*p == '\0') ? 0 : -1;
}

int flat_parse_panic_reason_bind(const char *line, char *var_out, size_t var_sz) {
    const char *p;
    const char *arrow;
    const char *start;
    const char *end;

    if (!line || !var_out || var_sz == 0) {
        return -1;
    }
    if (strncmp(line, "panicReason", 11) != 0) {
        return -1;
    }
    p = line + 11;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '(') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != ')') {
        return -1;
    }
    p++;
    arrow = strstr(p, "->");
    if (!arrow) {
        return -1;
    }
    p = arrow + 2;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    start = p;
    while (*p && (flat_ascii_is_alnum((unsigned char)*p) || *p == '_' || *p == '-')) {
        p++;
    }
    end = p;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0' || end == start) {
        return -1;
    }
    snprintf(var_out, var_sz, "%.*s", (int)(end - start), start);
    if (strcmp(var_out, "null") == 0 || strcmp(var_out, "true") == 0 || strcmp(var_out, "false") == 0) {
        return -1;
    }
    return 0;
}

int flat_parse_panic_loc_bind(const char *line, char *var_out, size_t var_sz) {
    const char *p;
    const char *arrow;
    const char *start;
    const char *end;

    if (!line || !var_out || var_sz == 0) {
        return -1;
    }
    if (strncmp(line, "panicLoc", 8) != 0) {
        return -1;
    }
    p = line + 8;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '(') {
        return -1;
    }
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != ')') {
        return -1;
    }
    p++;
    arrow = strstr(p, "->");
    if (!arrow) {
        return -1;
    }
    p = arrow + 2;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    start = p;
    while (*p && (flat_ascii_is_alnum((unsigned char)*p) || *p == '_' || *p == '-' || *p == '.' || *p == '#')) {
        p++;
    }
    end = p;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0' || end == start) {
        return -1;
    }
    snprintf(var_out, var_sz, "%.*s", (int)(end - start), start);
    if (strcmp(var_out, "null") == 0 || strcmp(var_out, "true") == 0 || strcmp(var_out, "false") == 0) {
        return -1;
    }
    return 0;
}

static int is_free_line(const char *line) {
    char tmp[64];
    return flat_parse_free_varname(line, tmp, sizeof tmp) == 0;
}

static int is_freeze_line(const char *line) {
    char tmp[64];
    return flat_parse_freeze_varname(line, tmp, sizeof tmp) == 0;
}

static int is_panic_reset_line(const char *line) {
    return flat_parse_panic_reset_line(line) == 0;
}

static int is_panic_reason_line(const char *line) {
    char tmp[64];
    return flat_parse_panic_reason_bind(line, tmp, sizeof tmp) == 0;
}

static int is_panic_loc_line(const char *line) {
    char tmp[64];
    return flat_parse_panic_loc_bind(line, tmp, sizeof tmp) == 0;
}

static int assign_rhs_is_native_call(const char *line) {
    char buf[FGIR_MAX_LINE];
    char *bind;
    char *value;
    FlatAssignSplitForm form;

    snprintf(buf, sizeof buf, "%s", line);
    if (flat_assign_split_line(buf, &bind, &value, &form) != 0) {
        return 0;
    }
    return flat_native_is_call_line(value);
}

static int parse_line_modifier(char *line, FgirLineMod *mod_out, const char *path, int line_no,
                               char *err, size_t err_size) {
    char *p = trim(line);

    *mod_out = FGIR_LINE_MOD_NONE;
    if (*p != '?' && *p != '~') {
        memmove(line, p, strlen(p) + 1);
        return 0;
    }
    if (p[1] == '?' || p[1] == '~') {
        snprintf(err, err_size, "%s:%d: line may have only one modifier (? or ~)", path, line_no);
        return -1;
    }
    *mod_out = (*p == '?') ? FGIR_LINE_MOD_Q : FGIR_LINE_MOD_TILDE;
    p++;
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    memmove(line, p, strlen(p) + 1);
    return 0;
}

static int line_mod_allowed(FgirInstrKind kind, const char *text) {
    if (kind == FGIR_IO) {
        return 1;
    }
    if (kind == FGIR_ASSIGN && assign_rhs_is_native_call(text)) {
        return 1;
    }
    return 0;
}

/* Typed bind uses `:<schema>`; do not treat those angle brackets as relational ops. */
static int schema_lt_at(const char *line, const char *p) {
    while (p > line && flat_ascii_is_space((unsigned char)p[-1])) {
        p--;
    }
    return p > line && p[-1] == ':';
}

static size_t skip_schema_angle_token(const char *line, size_t i) {
    if (!line[i] || line[i] != '<' || !schema_lt_at(line, &line[i])) {
        return i;
    }
    i++;
    while (line[i] && line[i] != '>') {
        i++;
    }
    if (line[i] == '>') {
        i++;
    }
    return i;
}

/* Assign sugar `[<]` / `[>]` (list prepend/append); skip inside guard scan. */
static size_t skip_list_edge_bracket(const char *line, size_t i) {
    if (!line[i] || line[i] != '[') {
        return i;
    }
    if ((line[i + 1] == '<' || line[i + 1] == '>') && line[i + 2] == ']') {
        return i + 3;
    }
    return i;
}

/* Comparison guards: ==, !=, <, >, <=, >= (outside quotes / ^…^ blobs). */
static int line_is_comparison_guard(const char *line) {
    size_t i;
    int in_s = 0;
    int in_d = 0;
    int in_blob = 0;

    if (!line) {
        return 0;
    }
    for (i = 0; line[i]; i++) {
        if (!in_s && !in_d && line[i] == '^') {
            in_blob = !in_blob;
            continue;
        }
        if (in_blob) {
            continue;
        }
        if (line[i] == '\'' && !in_d) {
            in_s = !in_s;
        } else if (line[i] == '"' && !in_s) {
            in_d = !in_d;
        } else if (!in_s && !in_d) {
            size_t after_edge = skip_list_edge_bracket(line, i);
            if (after_edge > i) {
                i = after_edge - 1;
                continue;
            }
            size_t after = skip_schema_angle_token(line, i);
            if (after > i) {
                i = after - 1;
                continue;
            }
            if (line[i] == '!' && line[i + 1] == '=') {
                return 1;
            }
            if (line[i] == '=' && line[i + 1] == '=') {
                return 1;
            }
            if (line[i] == '-' && line[i + 1] == '>') {
                i++;
                continue;
            }
            if (line[i] == '>' && line[i + 1] == '=') {
                return 1;
            }
            if (line[i] == '<' && line[i + 1] == '=') {
                return 1;
            }
            if (line[i] == '>' && line[i + 1] != '=') {
                return 1;
            }
            if (line[i] == '<' && line[i + 1] != '=') {
                return 1;
            }
        }
    }
    return 0;
}

typedef struct {
    char left[FGIR_MAX_LINE];
    char right[FGIR_MAX_LINE];
    char op[4];
} GuardCmpSplit;

static int split_guard_comparison(char *expr, GuardCmpSplit *out) {
    size_t i;
    size_t blen;
    char *oppos = NULL;
    int op_len = 0;
    int in_s = 0;
    int in_d = 0;
    int in_blob = 0;

    if (!expr || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    trim(expr);
    blen = strlen(expr);
    for (i = 0; i < blen; i++) {
        char c = expr[i];

        if (in_blob) {
            if (c == '^') {
                in_blob = 0;
            }
            continue;
        }
        if (!in_s && !in_d && c == '^') {
            in_blob = 1;
            continue;
        }
        if (in_s || in_d) {
            if (c == '\'' && !in_d) {
                in_s = !in_s;
            } else if (c == '"' && !in_s) {
                in_d = !in_d;
            }
            continue;
        }
        if (c == '\'' && !in_d) {
            in_s = !in_s;
        } else if (c == '"' && !in_s) {
            in_d = !in_d;
        } else if (!in_s && !in_d) {
            size_t after = skip_schema_angle_token(expr, i);
            if (after > i) {
                i = after - 1;
                continue;
            }
            if (i + 1 < blen && c == '!' && expr[i + 1] == '=') {
                oppos = expr + i;
                op_len = 2;
                break;
            }
            if (i + 1 < blen && c == '=' && expr[i + 1] == '=') {
                oppos = expr + i;
                op_len = 2;
                break;
            }
            if (i + 1 < blen && c == '-' && expr[i + 1] == '>') {
                i++;
                continue;
            }
            if (i + 1 < blen && c == '>' && expr[i + 1] == '=') {
                oppos = expr + i;
                op_len = 2;
                break;
            }
            if (i + 1 < blen && c == '<' && expr[i + 1] == '=') {
                oppos = expr + i;
                op_len = 2;
                break;
            }
            if (c == '>' && (i == 0 || expr[i - 1] != '-') &&
                (i + 1 >= blen || expr[i + 1] != '=')) {
                oppos = expr + i;
                op_len = 1;
                break;
            }
            if (c == '<' && (i + 1 >= blen || expr[i + 1] != '=')) {
                oppos = expr + i;
                op_len = 1;
                break;
            }
        }
    }
    if (!oppos) {
        return -1;
    }
    if (op_len <= 0 || op_len >= (int)sizeof out->op) {
        return -1;
    }
    memcpy(out->op, oppos, (size_t)op_len);
    out->op[op_len] = '\0';
    *oppos = '\0';
    snprintf(out->left, sizeof out->left, "%s", trim(expr));
    snprintf(out->right, sizeof out->right, "%s", trim(oppos + op_len));
    if (out->left[0] == '\0' || out->right[0] == '\0') {
        return -1;
    }
    return 0;
}

static int guard_sugar_operand_ok(const char *operand) {
    if (!operand || operand[0] == '\0') {
        return 0;
    }
    if (strstr(operand, "->") != NULL) {
        return 0;
    }
    return 1;
}

static int fgir_copy_line_checked(const char *src, char *dst, size_t dst_sz, const char *path,
                                  int line_no, char *err, size_t err_size) {
    size_t n;

    if (!src) {
        snprintf(err, err_size, "%s:%d: internal: missing line text", path, line_no);
        return -1;
    }
    n = strlen(src);
    if (n >= dst_sz) {
        snprintf(err, err_size, "%s:%d: line too long", path, line_no);
        return -1;
    }
    memcpy(dst, src, n + 1);
    return 0;
}

static int fgir_format_assign_line(char *dst, size_t dst_sz, const char *var, const char *rhs,
                                   const char *path, int line_no, char *err, size_t err_size) {
    size_t vn = strlen(var);
    size_t rn = strlen(rhs);

    if (vn + 3u + rn >= dst_sz) {
        snprintf(err, err_size, "%s:%d: line too long", path, line_no);
        return -1;
    }
    snprintf(dst, dst_sz, "%.*s = %.*s", (int)vn, var, (int)rn, rhs);
    return 0;
}

static int fgir_format_guard_cmp_line(char *dst, size_t dst_sz, const char *left, const char *op,
                                      const char *right, const char *path, int line_no, char *err,
                                      size_t err_size) {
    size_t ln = strlen(left);
    size_t on = strlen(op);
    size_t rn = strlen(right);

    if (ln + 1u + on + 1u + rn >= dst_sz) {
        snprintf(err, err_size, "%s:%d: guard expression too long", path, line_no);
        return -1;
    }
    snprintf(dst, dst_sz, "%.*s %.*s %.*s", (int)ln, left, (int)on, op, (int)rn, right);
    return 0;
}

/* Operand must be exactly module.fn(...), not .field after the call. */
static int guard_operand_is_whole_native_call(const char *operand) {
    char buf[FGIR_MAX_LINE];
    const char *rp;
    const char *tail;

    if (!operand || !flat_native_is_call_line(operand)) {
        return 0;
    }
    snprintf(buf, sizeof buf, "%s", operand);
    trim(buf);
    rp = strrchr(buf, ')');
    if (!rp) {
        return 0;
    }
    tail = rp + 1;
    while (*tail && flat_ascii_is_space((unsigned char)*tail)) {
        tail++;
    }
    return *tail == '\0';
}

static int guard_expr_needs_native_operand_sugar(const char *line, int fb_version) {
    char buf[FGIR_MAX_LINE];
    GuardCmpSplit sp;
    int left_whole;
    int right_whole;

    (void)fb_version;
    if (strstr(line, "->") != NULL) {
        return 0;
    }
    snprintf(buf, sizeof buf, "%s", line);
    if (!line_is_comparison_guard(buf)) {
        return 0;
    }
    if (split_guard_comparison(buf, &sp) != 0) {
        return 0;
    }
    left_whole = guard_operand_is_whole_native_call(sp.left);
    right_whole = guard_operand_is_whole_native_call(sp.right);
    /* guard_sugar applies only when both operands are whole native calls. */
    return left_whole && right_whole;
}

static int fgir_block_push_instr(FgirBlock *b, const char *text, FgirInstrKind kind,
                                 FgirLineMod mod, const char *line_label, int share_panic_index,
                                 FgirInstr **out_ins) {
    FgirInstr *ins;

    if (b->instr_count >= FGIR_MAX_INSTR) {
        return -1;
    }
    if (flat_fgir_reserve_instr(b, (size_t)b->instr_count + 1u) != 0) {
        return -1;
    }
    ins = &b->instr[b->instr_count];
    memset(ins, 0, sizeof *ins);
    ins->kind = kind;
    ins->line_mod = mod;
    snprintf(ins->text, sizeof ins->text, "%s", text);
    if (line_label && line_label[0]) {
        snprintf(ins->line_label, sizeof ins->line_label, "%s", line_label);
    }
    ins->index = b->instr_count + 1;
    ins->sugar_panic_share_index = share_panic_index;
    b->instr_count++;
    if (out_ins) {
        *out_ins = ins;
    }
    return 0;
}

static void fgir_block_apply_dense_line_label(FgirBlock *b, int first_instr,
                                               const char *line_label) {
    /* A source-line label identifies the final instruction produced by a dense packet. */
    if (!b || !line_label || !line_label[0] || b->instr_count <= first_instr) return;
    snprintf(b->instr[b->instr_count - 1].line_label,
             sizeof b->instr[b->instr_count - 1].line_label, "%s", line_label);
}

static int emit_guard_native_operand_sugar(FgirBlock *b, char *inner, FgirLineMod mod,
                                           const char *line_label, int *guard_sugar_serial,
                                           const char *path, int line_no, char *err,
                                           size_t err_size, FgirInstr **out_guard) {
    GuardCmpSplit sp;
    char lvar[64];
    char rvar[64];
    char assign_l[FGIR_MAX_LINE];
    char assign_r[FGIR_MAX_LINE];
    char guard_line[FGIR_MAX_LINE];
    char guard_left[FGIR_MAX_LINE];
    char guard_right[FGIR_MAX_LINE];
    int serial;
    int guard_idx;
    int left_native;
    int right_native;
    int steps;
    FgirInstr *gins;

    if (mod != FGIR_LINE_MOD_NONE) {
        snprintf(err, err_size,
                 "%s:%d: line modifier (? or ~) requires a native call on this line", path, line_no);
        return -1;
    }
    trim(inner);
    if (split_guard_comparison(inner, &sp) != 0) {
        snprintf(err, err_size,
                 "%s:%d: native operand guard requires a comparison (==, !=, <, >, <=, >=)", path,
                 line_no);
        return -1;
    }
    if (!guard_sugar_operand_ok(sp.left) || !guard_sugar_operand_ok(sp.right)) {
        snprintf(err, err_size,
                 "%s:%d: invalid guard comparison operand (assign native results to variables "
                 "first)",
                 path, line_no);
        return -1;
    }
    left_native = guard_operand_is_whole_native_call(sp.left);
    right_native = guard_operand_is_whole_native_call(sp.right);
    if (!left_native || !right_native) {
        snprintf(err, err_size, "%s:%d: internal: emit guard operand sugar without two native calls",
                 path, line_no);
        return -1;
    }
    serial = ++(*guard_sugar_serial);
    snprintf(lvar, sizeof lvar, "__guardL%d", serial);
    snprintf(rvar, sizeof rvar, "__guardR%d", serial);
    steps = 1 + (left_native ? 1 : 0) + (right_native ? 1 : 0);
    guard_idx = b->instr_count + steps;
    if (left_native) {
        if (fgir_format_assign_line(assign_l, sizeof assign_l, lvar, sp.left, path, line_no, err,
                                    err_size) != 0) {
            return -1;
        }
        if (fgir_block_push_instr(b, assign_l, FGIR_ASSIGN, FGIR_LINE_MOD_NONE, NULL, guard_idx,
                                  NULL) != 0) {
            snprintf(err, err_size, "%s:%d: too many instructions", path, line_no);
            return -1;
        }
        if (fgir_copy_line_checked(lvar, guard_left, sizeof guard_left, path, line_no, err,
                                   err_size) != 0) {
            return -1;
        }
    } else if (fgir_copy_line_checked(sp.left, guard_left, sizeof guard_left, path, line_no, err,
                                      err_size) != 0) {
        return -1;
    }
    if (right_native) {
        if (fgir_format_assign_line(assign_r, sizeof assign_r, rvar, sp.right, path, line_no, err,
                                    err_size) != 0) {
            return -1;
        }
        if (fgir_block_push_instr(b, assign_r, FGIR_ASSIGN, FGIR_LINE_MOD_NONE, NULL, guard_idx,
                                  NULL) != 0) {
            snprintf(err, err_size, "%s:%d: too many instructions", path, line_no);
            return -1;
        }
        if (fgir_copy_line_checked(rvar, guard_right, sizeof guard_right, path, line_no, err,
                                   err_size) != 0) {
            return -1;
        }
    } else if (fgir_copy_line_checked(sp.right, guard_right, sizeof guard_right, path, line_no,
                                      err, err_size) != 0) {
        return -1;
    }
    if (fgir_format_guard_cmp_line(guard_line, sizeof guard_line, guard_left, sp.op, guard_right,
                                   path, line_no, err, err_size) != 0) {
        return -1;
    }
    if (fgir_block_push_instr(b, guard_line, FGIR_GUARD, FGIR_LINE_MOD_NONE, line_label, 0,
                              &gins) != 0) {
        snprintf(err, err_size, "%s:%d: too many instructions", path, line_no);
        return -1;
    }
    if (out_guard) {
        *out_guard = gins;
    }
    return 0;
}

static FgirInstrKind classify(const char *line, int fb_version) {
    (void)fb_version;
    if (strcmp(line, "OK") == 0) {
        return FGIR_OK;
    }
    if (strcmp(line, "FAIL") == 0) {
        return FGIR_FAIL;
    }
    if (strcmp(line, "PANIC") == 0) {
        return FGIR_RAISE_PANIC;
    }
    if (strcmp(line, "next") == 0) {
        return FGIR_NEXT;
    }
    if (starts_with_kw(line, "return")) {
        return FGIR_RETURN;
    }
    if (starts_with_kw(line, "foreach")) {
        return FGIR_FOREACH;
    }
    if (starts_with_kw(line, "dowhile")) {
        return FGIR_DOWHILE;
    }
    if (starts_with_kw(line, "while")) {
        return FGIR_WHILE;
    }
    if (starts_with_kw(line, "loop")) {
        return FGIR_LOOP;
    }
    if (starts_with_kw(line, "for")) {
        return FGIR_FOR;
    }
    if (starts_with_kw(line, "call block")) {
        return FGIR_CALL_BLOCK;
    }
    if (starts_with_kw(line, "call")) {
        return FGIR_CALL;
    }
    if (starts_with_kw(line, "jump")) {
        return FGIR_JUMP;
    }
    if (is_panic_reason_line(line)) {
        return FGIR_PANIC_REASON;
    }
    if (is_panic_loc_line(line)) {
        return FGIR_PANIC_LOC;
    }
    if (is_panic_reset_line(line)) {
        return FGIR_PANIC_RESET;
    }
    if (strstr(line, "->") != NULL) {
        return FGIR_ASSIGN;
    }
    if (is_freeze_line(line)) {
        return FGIR_FREEZE;
    }
    if (is_free_line(line)) {
        return FGIR_FREE;
    }
    /* Native call lines stay FGIR_IO even when followed by == / != (FB6 parity). */
    if (flat_native_is_call_line(line)) {
        return FGIR_IO;
    }
    if (line_is_comparison_guard(line)) {
        return FGIR_GUARD;
    }
    if (strchr(line, '=') != NULL) {
        return FGIR_ASSIGN;
    }
    return FGIR_ASSIGN;
}

static int parse_block_header(char *line, FgirBlock *b, char *err, size_t err_size) {
    char *p = line + 1;
    char *paren = strchr(p, '(');
    int override_set = 0;
    uint32_t override = 0;

    b->param_count = 0;
    b->jump_block_max_override = -1;
    if (flat_block_header_strip_jump_block_max(line, &override_set, &override, err, err_size) != 0) {
        return -1;
    }
    if (override_set) {
        b->jump_block_max_override = (int32_t)override;
    }
    if (paren) {
        *paren = '\0';
        snprintf(b->label, sizeof b->label, "#%s", trim(p));
        {
            char args[256];
            char *end = strchr(paren + 1, ')');
            if (!end) {
                return -1;
            }
            *end = '\0';
            snprintf(args, sizeof args, "%s", paren + 1);
            {
                char *ap = args;
                char *tok;
                while (b->param_count < FGIR_MAX_PARAMS &&
                       (tok = flat_str_next(&ap, ',')) != NULL) {
                    snprintf(b->params[b->param_count], 64, "%s", trim(tok));
                    b->param_count++;
                }
            }
        }
    } else {
        snprintf(b->label, sizeof b->label, "#%s", trim(p));
    }
    return 0;
}

static void parse_call_block_extras(FgirInstr *ins) {
    char buf[FGIR_MAX_LINE];
    char *expr;
    char *arrow;

    snprintf(buf, sizeof buf, "%s", ins->text);
    expr = buf + strlen("call block");
    while (*expr == ' ' || *expr == '\t') {
        expr++;
    }
    arrow = strstr(expr, "->");
    if (arrow) {
        snprintf(ins->call_out, sizeof ins->call_out, "%s", trim(arrow + 2));
        *arrow = '\0';
        trim(expr);
    } else {
        ins->call_out[0] = '\0';
    }
    snprintf(ins->call_target, sizeof ins->call_target, "%s", expr);
}

static void parse_call_extras(FgirInstr *ins) {
    const char *s = ins->text;
    const char *hash = strstr(s, "#");
    const char *arrow = strstr(s, "->");
    if (hash) {
        const char *start = hash;
        const char *end = start + 1;
        while (*end && *end != '(' && *end != ' ' && *end != '\t') {
            end++;
        }
        snprintf(ins->call_target, sizeof ins->call_target, "%.*s", (int)(end - start), start);
    }
    if (arrow) {
        snprintf(ins->call_out, sizeof ins->call_out, "%s", trim((char *)(arrow + 2)));
    }
}

static void parse_io_bind(FgirInstr *ins) {
    char *arrow = strstr(ins->text, "->");
    if (!arrow) {
        ins->call_out[0] = '\0';
        return;
    }
    {
        char *bind = trim(arrow + 2);
        *arrow = '\0';
        trim(ins->text);
        snprintf(ins->call_out, sizeof ins->call_out, "%s", bind);
    }
}

static void strip_block_quotes(char *t) {
    size_t n;
    if (!t || !t[0]) {
        return;
    }
    if (t[0] == '\'' || t[0] == '"') {
        n = strlen(t);
        if (n >= 2 && t[n - 1] == t[0]) {
            t[n - 1] = '\0';
            memmove(t, t + 1, n - 1);
        }
    }
}

static void parse_loop_third_arg(const char *raw, char *dest, size_t dest_sz) {
    char buf[FGIR_MAX_LABEL];

    if (!raw || !dest || dest_sz == 0) {
        if (dest && dest_sz > 0) {
            dest[0] = '\0';
        }
        return;
    }
    snprintf(buf, sizeof buf, "%s", raw);
    trim(buf);
    strip_block_quotes(buf);
    if (buf[0] == '#') {
        snprintf(dest, dest_sz, "%s", buf);
        return;
    }
    snprintf(dest, dest_sz, "%s", buf);
}

static void parse_for_extras(FgirInstr *ins) {
    /* for(ntimes, i, '#block') */
    const char *s = ins->text;
    const char *lp = strchr(s, '(');
    const char *rp = strrchr(s, ')');
    char inner[FGIR_MAX_LINE];
    char *a;
    char *b;
    char *c;

    if (!lp || !rp || rp <= lp) {
        return;
    }
    snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
    if (flat_str_split_three(inner, &a, &b, &c) != 0) {
        return;
    }
    snprintf(ins->for_limit, sizeof ins->for_limit, "%s", a);
    snprintf(ins->foreach_item, sizeof ins->foreach_item, "%s", b);
    parse_loop_third_arg(c, ins->foreach_block, sizeof ins->foreach_block);
}

static void parse_loop_cond_token(const char *raw, char *cond, size_t cond_sz, uint8_t *is_var) {
    char buf[FGIR_MAX_LINE];
    size_t n;

    if (cond && cond_sz > 0) {
        cond[0] = '\0';
    }
    if (is_var) {
        *is_var = 0;
    }
    if (!raw || !cond || cond_sz == 0) {
        return;
    }
    snprintf(buf, sizeof buf, "%s", raw);
    trim(buf);
    if (buf[0] == '"' || buf[0] == '\'') {
        n = strlen(buf);
        if (n >= 2u && buf[n - 1] == buf[0]) {
            buf[n - 1] = '\0';
            memmove(buf, buf + 1, n - 1);
        }
        snprintf(cond, cond_sz, "%s", buf);
        return;
    }
    snprintf(cond, cond_sz, "%s", buf);
    if (is_var) {
        *is_var = 1;
    }
}

static void parse_while_extras(FgirInstr *ins) {
    const char *s = ins->text;
    const char *lp = strchr(s, '(');
    const char *rp = strrchr(s, ')');
    char inner[FGIR_MAX_LINE];
    char *a;
    char *b;

    ins->loop_cond[0] = '\0';
    ins->loop_cond_is_var = 0;
    if (!lp || !rp || rp <= lp) {
        return;
    }
    snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
    if (flat_str_split_two(inner, &a, &b) != 0) {
        /* while(cond) with an indented local body omits the explicit body ref. */
        parse_loop_cond_token(trim(inner), ins->loop_cond, sizeof ins->loop_cond,
                              &ins->loop_cond_is_var);
        return;
    }
    parse_loop_cond_token(trim(a), ins->loop_cond, sizeof ins->loop_cond, &ins->loop_cond_is_var);
    parse_loop_third_arg(b, ins->foreach_block, sizeof ins->foreach_block);
}

static void parse_loop_keyword_extras(FgirInstr *ins) {
    const char *s = ins->text;
    const char *lp = strchr(s, '(');
    const char *rp = strrchr(s, ')');
    char inner[FGIR_MAX_LINE];
    char *a;

    ins->loop_cond[0] = '\0';
    ins->loop_cond_is_var = 0;
    if (!lp || !rp || rp <= lp) {
        return;
    }
    snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
    a = flat_str_trim(inner);
    parse_loop_third_arg(a, ins->foreach_block, sizeof ins->foreach_block);
}

static void parse_foreach_extras(FgirInstr *ins) {
    /* foreach(coll, item, '#block') */
    const char *s = ins->text;
    const char *lp = strchr(s, '(');
    const char *rp = strrchr(s, ')');
    char inner[FGIR_MAX_LINE];
    char *a;
    char *b;
    char *c;

    if (!lp || !rp || rp <= lp) {
        return;
    }
    snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
    if (flat_str_split_three(inner, &a, &b, &c) != 0) {
        return;
    }
    (void)a;
    snprintf(ins->foreach_item, sizeof ins->foreach_item, "%s", b);
    parse_loop_third_arg(c, ins->foreach_block, sizeof ins->foreach_block);
}

static int line_is_use_directive(const char *p) {
    return starts_with_kw(p, "use");
}

static int finish_open_def(FgirProgram *out, int open_fn_idx, const char *path, int line_no,
                           char *err, size_t err_size) {
    FgirFunction *fn;
    const FgirBlock *impl = NULL;
    int bi;

    if (open_fn_idx < 0 || open_fn_idx >= out->function_count) {
        return 0;
    }
    fn = &out->functions[open_fn_idx];
    for (bi = 0; bi < out->block_count; bi++) {
        if (strcmp(out->blocks[bi].label, fn->impl_label) == 0) {
            impl = &out->blocks[bi];
            break;
        }
    }
    if (!impl) {
        snprintf(err, err_size, "%s:%d: missing body for def %s", path, line_no, fn->name);
        return -1;
    }
    return flat_func_finish_def(fn, impl, out->func_var_slots_manual, err, err_size);
}

static int fgir_dense_unit_copy_catalog(FgirProgram *out, const FlatFbDenseCatalog *cat,
                                        const char *path, char *err, size_t err_size) {
    FgirDenseUnit *unit = NULL;
    int i;
    if (!out || !cat || !path || out->dense_unit_count != 0) return -1;
    if (flat_fgir_reserve_dense_units(out, 1u) != 0) goto oom;
    unit = &out->dense_units[0];
    memset(unit, 0, sizeof(*unit));
    snprintf(unit->source_path, sizeof(unit->source_path), "%s", path);
    for (i = 0; i < cat->pool_count; i++)
        if (flat_fgir_dense_table_append(&unit->pool, cat->pool[i]) != 0) goto oom;
    for (i = 0; i < cat->slots_count; i++)
        if (flat_fgir_dense_table_append(&unit->slots, cat->slots[i]) != 0) goto oom;
    for (i = 0; i < cat->natives_count; i++)
        if (flat_fgir_dense_table_append(&unit->natives, cat->natives[i]) != 0) goto oom;
    for (i = 0; i < cat->defs_count; i++)
        if (flat_fgir_dense_table_append(&unit->defs, cat->defs[i]) != 0) goto oom;
    out->dense_unit_count = 1;
    return 0;
oom:
    if (unit) {
        flat_fgir_dense_table_free(&unit->pool);
        flat_fgir_dense_table_free(&unit->slots);
        flat_fgir_dense_table_free(&unit->natives);
        flat_fgir_dense_table_free(&unit->defs);
        memset(unit, 0, sizeof(*unit));
    }
    snprintf(err, err_size, "%s: out of memory while storing dense unit catalog", path);
    return -1;
}

int flat_parse_unit(const char *path, int allow_main, FgirProgram *out, char *err, size_t err_size) {
    FILE *f;
    char line[FGIR_MAX_LINE + 8];
    int line_no = 0;
    int cur = -1;
    int in_block_comment = 0;
    int in_header = 1;
    int open_fn_idx = -1;
    int open_fn_sugar_base = -1;
    int schema_cur = -1;
    int hdr;
    int fb_version = 6;
    LocalBlockFrame local_frames[64];
    int local_depth = 0;
    int local_serial = 0;
    int guard_sugar_serial = 0;
    int pending_local = 0;
    int pending_required = 0;
    int pending_owner_indent = 0;
    int pending_parent_block = -1;
    int pending_terminate_on_end = 0;
    char pending_label[FGIR_MAX_LABEL];
    FlatBlockAttrPending block_attr_pending;
    FlatFbDenseCatalog fb_cat;
    FlatFbSectionKind fb_section = FLAT_FB_SECTION_NONE;

    if (!path || !out) {
        return -1;
    }
    if (flat_fb_version_from_env(&fb_version, err, err_size) != 0) {
        return -1;
    }
    flat_fgir_free(out);
    memset(out, 0, sizeof *out);
    flat_block_attr_pending_init(&block_attr_pending);
    flat_fb_dense_catalog_init(&fb_cat);
    pending_label[0] = '\0';
    out->main_index = -1;
    flat_func_meta_init(out);

    f = fopen(path, "r");
    if (!f) {
        snprintf(err, err_size, "cannot open %s", path);
        return -1;
    }

    while (fgets(line, sizeof line, f)) {
        char *p;
        int indent = line_indent_width(line);
        line_no++;
        if (schema_cur >= 0 && (line[0] == ' ' || line[0] == '\t')) {
            FgirSchemaDecl *sd = &out->schemas[schema_cur];
            char fkey[FGIR_OBJ_KEY_MAX + 1];
            char fspec[FGIR_SCHEMA_TYPE_SPEC_MAX + 1];
            char body[FGIR_MAX_LINE + 8];
            char *bp;

            if (in_block_comment) {
                bp = trim(line);
                if (line_is_block_comment_close(bp)) {
                    in_block_comment = 0;
                } else if (line_is_block_comment_open(bp)) {
                    snprintf(err, err_size, "%s:%d: nested block comment", path, line_no);
                    fclose(f);
                    return -1;
                }
                continue;
            }
            snprintf(body, sizeof body, "%s", line);
            bp = trim(body);
            if (line_is_block_comment_open(bp)) {
                in_block_comment = 1;
                continue;
            }
            if (flat_schema_body_line_ignorable(bp)) {
                continue;
            }
            if (flat_schema_parse_field_line(line, fkey, sizeof fkey, fspec, sizeof fspec) != 0 ||
                sd->field_count >= FGIR_SCHEMA_FIELD_MAX) {
                snprintf(err, err_size, "%s:%d: bad schema field", path, line_no);
                fclose(f);
                return -1;
            }
            snprintf(sd->field_keys[sd->field_count], sizeof sd->field_keys[sd->field_count], "%s",
                     fkey);
            snprintf(sd->field_specs[sd->field_count], sizeof sd->field_specs[sd->field_count],
                     "%s", fspec);
            sd->field_count++;
            continue;
        }
        if (fb_section != FLAT_FB_SECTION_NONE && (line[0] == ' ' || line[0] == '\t')) {
            char body[FGIR_MAX_LINE + 8];
            char *bp;

            if (in_block_comment) {
                bp = trim(line);
                if (line_is_block_comment_close(bp)) {
                    in_block_comment = 0;
                } else if (line_is_block_comment_open(bp)) {
                    snprintf(err, err_size, "%s:%d: nested block comment", path, line_no);
                    fclose(f);
                    return -1;
                }
                continue;
            }
            snprintf(body, sizeof body, "%s", line);
            bp = trim(body);
            if (line_is_block_comment_open(bp)) {
                in_block_comment = 1;
                continue;
            }
            if (*bp == '\0' || line_is_line_comment(bp)) {
                continue;
            }
            if (flat_fb_dense_append_body_line(bp, &fb_cat, fb_section, path, line_no, err,
                                               err_size) != 0) {
                fclose(f);
                return -1;
            }
            continue;
        }
        p = trim(line);
        if (in_block_comment) {
            if (line_is_block_comment_close(p)) {
                in_block_comment = 0;
                continue;
            }
            if (line_is_block_comment_open(p)) {
                snprintf(err, err_size, "%s:%d: nested block comment", path, line_no);
                fclose(f);
                return -1;
            }
            continue;
        }
        if (*p == '\0') {
            continue;
        }
        if (line_is_block_comment_open(p)) {
            in_block_comment = 1;
            continue;
        }
        if (line_is_line_comment(p)) {
            continue;
        }
        if (fb_section != FLAT_FB_SECTION_NONE && line[0] != ' ' && line[0] != '\t') {
            fb_section = FLAT_FB_SECTION_NONE;
        }
        if (strncmp(p, "@fb:", 4) == 0) {
            if (cur >= 0 || open_fn_idx >= 0) {
                snprintf(err, err_size, "%s:%d: @fb:* must appear before blocks", path, line_no);
                fclose(f);
                return -1;
            }
            {
                int fh = flat_fb_dense_parse_header_line(p, &fb_cat, &fb_section, path, line_no, err,
                                                           err_size);
                if (fh < 0) {
                    fclose(f);
                    return -1;
                }
                if (fh > 0) {
                    continue;
                }
            }
        }
        {
            int lr = flat_runtime_limits_parse_line(p, &out->runtime_limits,
                                                    &out->runtime_limits_mask, err, err_size);
            if (lr < 0) {
                char detail[256];
                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            if (lr > 0) {
                if (!in_header || cur >= 0) {
                    snprintf(err, err_size,
                             "%s:%d: @list/@obj/@string pool limit directives must appear before "
                             "any block",
                             path, line_no);
                    fclose(f);
                    return -1;
                }
                continue;
            }
        }
        {
            int ar = flat_block_attr_parse_line(p, &block_attr_pending, path, line_no, err,
                                                err_size);
            if (ar < 0) {
                char detail[256];
                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            if (ar > 0) {
                continue;
            }
        }

        /* Local blocks are delimited only by indentation. Terminal instructions
         * (next/return/OK/FAIL) remain ordinary instructions inside the block. */
        if (pending_local) {
            if (indent > pending_owner_indent) {
                int local_idx;
                if (local_depth >= (int)(sizeof local_frames / sizeof local_frames[0])) {
                    snprintf(err, err_size, "%s:%d: local block nesting is too deep", path, line_no);
                    fclose(f);
                    return -1;
                }
                if (append_local_block(out, pending_label, &local_idx, path, line_no, err, err_size) != 0) {
                    fclose(f);
                    return -1;
                }
                local_frames[local_depth].parent_block = pending_parent_block;
                local_frames[local_depth].body_indent = indent;
                local_frames[local_depth].block_index = local_idx;
                local_frames[local_depth].terminate_on_end = pending_terminate_on_end;
                local_frames[local_depth].require_panic_terminal =
                    strncmp(pending_label, "#panic.", 7) == 0;
                local_depth++;
                cur = local_idx;
            } else if (pending_required) {
                snprintf(err, err_size, "%s:%d: %s requires an indented local block", path, line_no,
                         pending_label);
                fclose(f);
                return -1;
            }
            pending_local = 0;
            pending_required = 0;
            pending_terminate_on_end = 0;
            pending_label[0] = '\0';
        }
        while (local_depth > 0 && indent < local_frames[local_depth - 1].body_indent) {
            LocalBlockFrame *frame = &local_frames[local_depth - 1];
            if (frame->terminate_on_end &&
                append_local_block_terminator(out, frame->block_index, path, line_no,
                                              err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            if (frame->require_panic_terminal &&
                validate_local_panic_terminal(out, frame->block_index, path, line_no,
                                              err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            cur = frame->parent_block;
            local_depth--;
        }
        if (cur < 0) {
            int sr = try_begin_schema(out, path, line_no, p, &schema_cur, err, err_size);
            if (sr < 0) {
                fclose(f);
                return -1;
            }
            if (sr > 0) {
                continue;
            }
            if (schema_cur >= 0) {
                schema_cur = -1;
            }
        }
        if (in_header) {
            int sr = try_begin_schema(out, path, line_no, p, &schema_cur, err, err_size);
            if (sr < 0) {
                fclose(f);
                return -1;
            }
            if (sr > 0) {
                continue;
            }
            if (line_is_use_directive(p)) {
                continue;
            }
            {
                uint32_t jbmax = 0;
                int jr = flat_parse_jump_block_max_directive(p, &jbmax, err, err_size);
                if (jr < 0) {
                    char detail[256];
                    snprintf(detail, sizeof detail, "%s", err);
                    snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                    fclose(f);
                    return -1;
                }
                if (jr > 0) {
                    if (out->jump_block_max_global_set) {
                        snprintf(err, err_size, "%s:%d: duplicate jump:blockMax", path, line_no);
                        fclose(f);
                        return -1;
                    }
                    out->jump_block_max_global = jbmax;
                    out->jump_block_max_global_set = 1;
                    continue;
                }
            }
            if (strncmp(p, "mod(", 4) == 0 || strncmp(p, "export", 6) == 0 ||
                strncmp(p, "func:", 5) == 0) {
                if (flat_func_parse_header_line(p, out, path, line_no, err, err_size) < 0) {
                    fclose(f);
                    return -1;
                }
                continue;
            }
            hdr = flat_func_parse_header_line(p, out, path, line_no, err, err_size);
            if (hdr < 0) {
                fclose(f);
                return -1;
            }
            if (hdr == 0) {
                continue;
            }
            if (starts_with_kw(p, "def")) {
                in_header = 0;
            } else if (*p != '#') {
                snprintf(err, err_size, "%s:%d: expected use, func header, def, or block", path,
                         line_no);
                fclose(f);
                return -1;
            } else {
                in_header = 0;
            }
        } else if (line_is_use_directive(p)) {
            snprintf(err, err_size, "%s:%d: use must appear before any block", path, line_no);
            fclose(f);
            return -1;
        }
        if (strncmp(p, "func:", 5) == 0) {
            if (finish_open_def(out, open_fn_idx, path, line_no, err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            open_fn_idx = -1;
            open_fn_sugar_base = -1;
            if (flat_func_parse_header_line(p, out, path, line_no, err, err_size) < 0) {
                fclose(f);
                return -1;
            }
            continue;
        }
        if (starts_with_kw(p, "def")) {
            FgirFunction *fn;

            if (finish_open_def(out, open_fn_idx, path, line_no, err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            open_fn_idx = -1;
            open_fn_sugar_base = -1;
            if (out->function_count >= FGIR_MAX_FUNCTIONS) {
                snprintf(err, err_size, "%s:%d: too many functions", path, line_no);
                fclose(f);
                return -1;
            }
            if (flat_fgir_reserve_functions(out, (size_t)out->function_count + 1u) != 0) {
                snprintf(err, err_size, "%s:%d: out of memory while growing FGIR functions", path, line_no);
                fclose(f);
                return -1;
            }
            fn = &out->functions[out->function_count];
            if (flat_func_parse_def_header(p, fn, out, err, err_size) != 0) {
                char detail[FGIR_MAX_LINE];

                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            open_fn_idx = out->function_count++;
            open_fn_sugar_base = open_fn_idx;
            if (flat_func_check_new_def_overload(out, open_fn_idx, err, err_size) != 0) {
                out->function_count--;
                open_fn_sugar_base = -1;
                char detail[FGIR_MAX_LINE];

                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            if (out->block_count >= FGIR_MAX_BLOCKS) {
                snprintf(err, err_size, "%s:%d: too many blocks", path, line_no);
                fclose(f);
                return -1;
            }
            if (flat_fgir_reserve_blocks(out, (size_t)out->block_count + 1u) != 0) {
                snprintf(err, err_size, "%s:%d: out of memory while growing FGIR blocks", path, line_no);
                fclose(f);
                return -1;
            }
            cur = out->block_count++;
            memset(&out->blocks[cur], 0, sizeof out->blocks[cur]);
            out->blocks[cur].jump_block_max_override = -1;
            snprintf(out->blocks[cur].label, FGIR_MAX_LABEL, "%s", fn->impl_label);
            flat_block_attr_pending_apply(&block_attr_pending, &out->blocks[cur]);
            continue;
        }
        if (*p == '#') {
            schema_cur = -1;
            if (finish_open_def(out, open_fn_idx, path, line_no, err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            open_fn_idx = -1;
            open_fn_sugar_base = -1;
            if (out->block_count >= FGIR_MAX_BLOCKS) {
                snprintf(err, err_size, "%s:%d: too many blocks", path, line_no);
                fclose(f);
                return -1;
            }
            if (flat_fgir_reserve_blocks(out, (size_t)out->block_count + 1u) != 0) {
                snprintf(err, err_size, "%s:%d: out of memory while growing FGIR blocks", path, line_no);
                fclose(f);
                return -1;
            }
            cur = out->block_count++;
            if (parse_block_header(p, &out->blocks[cur], err, err_size) != 0) {
                char detail[256];
                snprintf(detail, sizeof detail, "%s", err[0] ? err : "bad block header");
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            if (strcmp(out->blocks[cur].label, "#main") == 0) {
                if (!allow_main) {
                    snprintf(err, err_size, "%s:%d: #main not allowed in imported module", path, line_no);
                    fclose(f);
                    return -1;
                }
                if (out->main_index >= 0) {
                    snprintf(err, err_size, "%s:%d: duplicate #main", path, line_no);
                    fclose(f);
                    return -1;
                }
                out->main_index = cur;
            }
            flat_block_attr_pending_apply(&block_attr_pending, &out->blocks[cur]);
            continue;
        }
        if (open_fn_idx >= 0 && open_fn_sugar_base >= 0 && flat_func_is_def_clause_line(p)) {
            const FgirFunction *proto;
            FgirFunction *fn;

            if (finish_open_def(out, open_fn_idx, path, line_no, err, err_size) != 0) {
                fclose(f);
                return -1;
            }
            if (out->function_count >= FGIR_MAX_FUNCTIONS) {
                snprintf(err, err_size, "%s:%d: too many functions", path, line_no);
                fclose(f);
                return -1;
            }
            if (flat_fgir_reserve_functions(out, (size_t)out->function_count + 1u) != 0) {
                snprintf(err, err_size, "%s:%d: out of memory while growing FGIR functions", path, line_no);
                fclose(f);
                return -1;
            }
            /* Reserve before taking either pointer: realloc may move the prototype. */
            proto = &out->functions[open_fn_sugar_base];
            fn = &out->functions[out->function_count];
            if (flat_func_parse_def_clause_line(p, fn, proto, out, err, err_size) != 0) {
                char detail[FGIR_MAX_LINE];

                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            open_fn_idx = out->function_count++;
            if (flat_func_check_new_def_overload(out, open_fn_idx, err, err_size) != 0) {
                out->function_count--;
                char detail[FGIR_MAX_LINE];

                snprintf(detail, sizeof detail, "%s", err);
                snprintf(err, err_size, "%s:%d: %s", path, line_no, detail);
                fclose(f);
                return -1;
            }
            if (out->block_count >= FGIR_MAX_BLOCKS) {
                snprintf(err, err_size, "%s:%d: too many blocks", path, line_no);
                fclose(f);
                return -1;
            }
            if (flat_fgir_reserve_blocks(out, (size_t)out->block_count + 1u) != 0) {
                snprintf(err, err_size, "%s:%d: out of memory while growing FGIR blocks", path, line_no);
                fclose(f);
                return -1;
            }
            cur = out->block_count++;
            memset(&out->blocks[cur], 0, sizeof(out->blocks[cur]));
            out->blocks[cur].jump_block_max_override = -1;
            snprintf(out->blocks[cur].label, FGIR_MAX_LABEL, "%s", fn->impl_label);
            continue;
        }
        if (cur < 0) {
            snprintf(err, err_size, "%s:%d: instruction outside block", path, line_no);
            fclose(f);
            return -1;
        }
        if (block_attr_pending.attr_count > 0 || block_attr_pending.jump_override_set) {
            snprintf(err, err_size,
                     "%s:%d: @ directive must immediately precede a block header", path, line_no);
            fclose(f);
            return -1;
        }
        {
            char dense_buf[FLAT_FB_DENSE_MAX_LINES][FGIR_MAX_LINE];
            int dense_n = 0;
            int dense_i;
            const char *dense_src[FLAT_FB_DENSE_MAX_LINES];
            int dense_total = 0;

            if (p[0] == '&') {
                char dense_work[FGIR_MAX_LINE + 8];
                char dense_line_label[64];
                const char *dense_p;
                int dense_first_instr = out->blocks[cur].instr_count;
                snprintf(dense_work, sizeof dense_work, "%s", p);
                dense_line_label[0] = '\0';
                if (flat_line_label_strip_eol(dense_work, dense_line_label,
                                              sizeof dense_line_label, path, line_no,
                                              err, err_size) < 0) {
                    fclose(f);
                    return -1;
                }
                {
                    char dense_segments[FLAT_FB_DENSE_MAX_LINES][FGIR_MAX_LINE];
                    int dense_segment_count = 0;
                    int dense_seg_i;
                    if (flat_fb_dense_split_packet(dense_work, dense_segments,
                                                   FLAT_FB_DENSE_MAX_LINES,
                                                   &dense_segment_count, path, line_no,
                                                   err, err_size) != 0) {
                        fclose(f);
                        return -1;
                    }
                    for (dense_seg_i = 0; dense_seg_i < dense_segment_count; dense_seg_i++) {
                int dense_segment_first_instr = out->blocks[cur].instr_count;
                dense_n = 0;
                dense_p = dense_segments[dense_seg_i];
                FgirInstr dense_func_calls[FLAT_FB_DENSE_MAX_LINES];
                int func_call_rc = flat_fb_dense_parse_func_call_line(
                    dense_p, &fb_cat, dense_func_calls, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                    path, line_no, err, err_size);
                if (func_call_rc < 0) {
                    fclose(f);
                    return -1;
                }
                if (func_call_rc > 0) {
                    for (dense_i = 0; dense_i < dense_n; dense_i++) {
                        FgirInstr *dst = NULL;
                        if (flat_fb_dense_populate_structured_packet(
                                dense_p, &fb_cat, &dense_func_calls[dense_i], 1,
                                path, line_no, err, err_size) != 0) {
                            fclose(f);
                            return -1;
                        }
                        if (fgir_block_push_instr(&out->blocks[cur], dense_func_calls[dense_i].text,
                                                  FGIR_FUNC_CALL, FGIR_LINE_MOD_NONE,
                                                  NULL, 0, &dst) != 0 || !dst) {
                            snprintf(err, err_size, "%s:%d: unable to append dense function call",
                                     path, line_no);
                            fclose(f);
                            return -1;
                        }
                        {
                            int idx = dst->index;
                            *dst = dense_func_calls[dense_i];
                            dst->index = idx;
                        }
                    }
                    fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                }
                FgirInstrKind terminal_kinds[FLAT_FB_DENSE_MAX_LINES];
                int terminal_count = 0;
                int terminal_rc = flat_fb_dense_parse_terminal_line(
                    dense_p, terminal_kinds, FLAT_FB_DENSE_MAX_LINES, &terminal_count,
                    path, line_no, err, err_size);
                if (terminal_rc < 0) {
                    fclose(f);
                    return -1;
                }
                if (terminal_rc > 0) {
                    int ti;
                    for (ti = 0; ti < terminal_count; ti++) {
                        const char *text = terminal_kinds[ti] == FGIR_OK ? "OK" :
                                           terminal_kinds[ti] == FGIR_FAIL ? "FAIL" :
                                           terminal_kinds[ti] == FGIR_NEXT ? "next" : "return";
                        if (fgir_block_push_instr(&out->blocks[cur], text, terminal_kinds[ti],
                                                  FGIR_LINE_MOD_NONE, NULL, 0, NULL) != 0) {
                            snprintf(err, err_size, "%s:%d: unable to append dense terminal instruction",
                                     path, line_no);
                            fclose(f);
                            return -1;
                        }
                    }
                    fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                }
                {
                    int assign_rc = flat_fb_dense_parse_assign_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (assign_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (assign_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      FGIR_ASSIGN, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, NULL) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense assignment instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                        }
                        if (flat_fb_dense_populate_structured_packet(
                                dense_p, &fb_cat,
                                &out->blocks[cur].instr[dense_segment_first_instr], dense_n,
                                path, line_no, err, err_size) != 0) {
                            fclose(f);
                            return -1;
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    int guard_rc = flat_fb_dense_parse_guard_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (guard_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (guard_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      FGIR_GUARD, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, NULL) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense guard instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                        }
                        if (flat_fb_dense_populate_structured_packet(
                                dense_p, &fb_cat,
                                &out->blocks[cur].instr[dense_segment_first_instr], dense_n,
                                path, line_no, err, err_size) != 0) {
                            fclose(f);
                            return -1;
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    int call_block_rc = flat_fb_dense_parse_call_block_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (call_block_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (call_block_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstr *call_ins = NULL;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      FGIR_CALL_BLOCK, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, &call_ins) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense call-block instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                            parse_call_block_extras(call_ins);
                            if (flat_fb_dense_populate_structured_packet(
                                    dense_p, &fb_cat, call_ins, 1,
                                    path, line_no, err, err_size) != 0) {
                                fclose(f);
                                return -1;
                            }
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    int call_rc = flat_fb_dense_parse_call_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (call_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (call_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstr *call_ins = NULL;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      FGIR_CALL, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, &call_ins) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense call instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                            parse_call_extras(call_ins);
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    FgirInstrKind lifecycle_kinds[FLAT_FB_DENSE_MAX_LINES];
                    int lifecycle_rc = flat_fb_dense_parse_lifecycle_line(
                        dense_p, &fb_cat, dense_buf, lifecycle_kinds, FLAT_FB_DENSE_MAX_LINES,
                        &dense_n, path, line_no, err, err_size);
                    if (lifecycle_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (lifecycle_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      lifecycle_kinds[dense_i], FGIR_LINE_MOD_NONE,
                                                      NULL, 0, NULL) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense lifecycle instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    FgirInstrKind panic_kinds[FLAT_FB_DENSE_MAX_LINES];
                    int panic_rc = flat_fb_dense_parse_panic_line(
                        dense_p, &fb_cat, dense_buf, panic_kinds, FLAT_FB_DENSE_MAX_LINES,
                        &dense_n, path, line_no, err, err_size);
                    if (panic_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (panic_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstr *panic_ins = NULL;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      panic_kinds[dense_i], FGIR_LINE_MOD_NONE,
                                                      NULL, 0, &panic_ins) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense panic instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                            if (flat_fb_dense_populate_structured_packet(
                                    dense_p, &fb_cat, panic_ins, 1,
                                    path, line_no, err, err_size) != 0) {
                                fclose(f);
                                return -1;
                            }
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    FgirInstrKind loop_kinds[FLAT_FB_DENSE_MAX_LINES];
                    int loop_rc = flat_fb_dense_parse_loop_line(
                        dense_p, &fb_cat, dense_buf, loop_kinds, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (loop_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (loop_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstr *loop_ins = NULL;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      loop_kinds[dense_i], FGIR_LINE_MOD_NONE,
                                                      NULL, 0, &loop_ins) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense loop instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                            if (loop_ins->kind == FGIR_WHILE || loop_ins->kind == FGIR_DOWHILE)
                                parse_while_extras(loop_ins);
                            else if (loop_ins->kind == FGIR_FOREACH)
                                parse_foreach_extras(loop_ins);
                            else if (loop_ins->kind == FGIR_FOR)
                                parse_for_extras(loop_ins);
                            else
                                parse_loop_keyword_extras(loop_ins);
                            if (flat_fb_dense_populate_structured_packet(
                                    dense_p, &fb_cat, loop_ins, 1,
                                    path, line_no, err, err_size) != 0) {
                                fclose(f);
                                return -1;
                            }
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    int jump_rc = flat_fb_dense_parse_jump_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (jump_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (jump_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstr *jump_ins = NULL;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      FGIR_JUMP, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, &jump_ins) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense jump instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                            parse_call_extras(jump_ins);
                            if (flat_fb_dense_populate_structured_packet(
                                    dense_p, &fb_cat, jump_ins, 1,
                                    path, line_no, err, err_size) != 0) {
                                fclose(f);
                                return -1;
                            }
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    int native_rc = flat_fb_dense_parse_native_line(
                        dense_p, &fb_cat, dense_buf, FLAT_FB_DENSE_MAX_LINES, &dense_n,
                        path, line_no, err, err_size);
                    if (native_rc < 0) {
                        fclose(f);
                        return -1;
                    }
                    if (native_rc > 0) {
                        for (dense_i = 0; dense_i < dense_n; dense_i++) {
                            FgirInstrKind native_kind =
                                strstr(dense_buf[dense_i], " -> ") != NULL
                                    ? FGIR_ASSIGN : FGIR_IO;
                            if (fgir_block_push_instr(&out->blocks[cur], dense_buf[dense_i],
                                                      native_kind, FGIR_LINE_MOD_NONE,
                                                      NULL, 0, NULL) != 0) {
                                snprintf(err, err_size,
                                         "%s:%d: unable to append dense native instruction",
                                         path, line_no);
                                fclose(f);
                                return -1;
                            }
                        }
                        if (flat_fb_dense_populate_structured_packet(
                                dense_p, &fb_cat,
                                &out->blocks[cur].instr[dense_segment_first_instr], dense_n,
                                path, line_no, err, err_size) != 0) {
                            fclose(f);
                            return -1;
                        }
                        fgir_block_apply_dense_line_label(&out->blocks[cur], dense_first_instr,
                                                      dense_seg_i == dense_segment_count - 1 ? dense_line_label : "");
                    continue;
                    }
                }
                {
                    char expanded[FLAT_FB_DENSE_MAX_LINES][FGIR_MAX_LINE];
                    int expanded_n = 0;
                    const char *seg_preview = dense_p;

                    if (flat_fb_dense_expand_line(dense_p, &fb_cat, expanded,
                                                  FLAT_FB_DENSE_MAX_LINES, &expanded_n,
                                                  path, line_no, err, err_size) != 0) {
                        fclose(f);
                        return -1;
                    }
                    while (*seg_preview == '&' || flat_ascii_is_space((unsigned char)*seg_preview)) {
                        seg_preview++;
                    }
                    snprintf(err, err_size,
                             "%s:%d: unsupported dense segment (missing direct parser): %s",
                             path, line_no, seg_preview[0] ? seg_preview : "(empty)");
                    fclose(f);
                    return -1;
                }
                    }
                }
                dense_n = dense_total;
            } else {
                dense_n = 1;
                dense_src[0] = p;
            }

            for (dense_i = 0; dense_i < dense_n; dense_i++) {
            FgirBlock *b = &out->blocks[cur];
            {
                char work[FGIR_MAX_LINE + 8];
                char line_label[64];
                FgirLineMod line_mod = FGIR_LINE_MOD_NONE;
                FgirInstr *ins = NULL;

                line_label[0] = '\0';
                snprintf(work, sizeof work, "%s", dense_src[dense_i]);
                if (parse_line_modifier(work, &line_mod, path, line_no, err, err_size) < 0) {
                    fclose(f);
                    return -1;
                }
                if (flat_line_label_strip_eol(work, line_label, sizeof line_label, path, line_no,
                                              err, err_size) < 0) {
                    fclose(f);
                    return -1;
                }
                if (guard_expr_needs_native_operand_sugar(work, fb_version)) {
                    char sugar_inner[FGIR_MAX_LINE];
                    FgirInstr *guard_ins = NULL;

                    if (fgir_copy_line_checked(work, sugar_inner, sizeof sugar_inner, path, line_no,
                                               err, err_size) != 0) {
                        fclose(f);
                        return -1;
                    }
                    if (emit_guard_native_operand_sugar(
                            b, sugar_inner, line_mod, line_label, &guard_sugar_serial, path,
                            line_no, err, err_size, &guard_ins) != 0) {
                        fclose(f);
                        return -1;
                    }
                    ins = guard_ins;
                } else {
                    if (line_mod != FGIR_LINE_MOD_NONE && line_is_comparison_guard(work)) {
                        snprintf(err, err_size,
                                 "%s:%d: line modifier (? or ~) requires a native call on this "
                                 "line",
                                 path, line_no);
                        fclose(f);
                        return -1;
                    }
                    if (b->instr_count >= FGIR_MAX_INSTR) {
                        snprintf(err, err_size, "%s:%d: too many instructions", path, line_no);
                        fclose(f);
                        return -1;
                    }
                    if (flat_fgir_reserve_instr(b, (size_t)b->instr_count + 1u) != 0) {
                        snprintf(err, err_size, "%s:%d: out of memory while growing FGIR "
                                               "instructions",
                                 path, line_no);
                        fclose(f);
                        return -1;
                    }
                    ins = &b->instr[b->instr_count];
                    memset(ins, 0, sizeof *ins);
                    if (strlen(work) >= sizeof ins->text) {
                        snprintf(err, err_size, "%s:%d: line too long", path, line_no);
                        fclose(f);
                        return -1;
                    }
                    memcpy(ins->text, work, strlen(work) + 1);
                    ins->line_mod = line_mod;
                    if (line_label[0]) {
                        snprintf(ins->line_label, sizeof ins->line_label, "%s", line_label);
                    }
                    if (flat_list_path_delete_normalize(ins->text)) {
                        ins->kind = FGIR_LIST_PATH_DELETE;
                    } else {
                        ins->kind = classify(ins->text, fb_version);
                    }
                    (void)flat_func_try_classify_call(ins->text, out, ins);
                    if (ins->line_mod != FGIR_LINE_MOD_NONE &&
                        !line_mod_allowed(ins->kind, ins->text)) {
                        snprintf(err, err_size,
                                 "%s:%d: line modifier (? or ~) requires a native call on this "
                                 "line",
                                 path, line_no);
                        fclose(f);
                        return -1;
                    }
                    ins->index = b->instr_count + 1;
                    b->instr_count++;
                }
                if (!ins) {
                    snprintf(err, err_size, "%s:%d: internal parse error", path, line_no);
                    fclose(f);
                    return -1;
                }
            if (ins->kind == FGIR_CALL_BLOCK) {
                parse_call_block_extras(ins);
                if (ins->call_target[0] == '\0') {
                    snprintf(err, err_size, "%s:%d: call block requires a block id expression",
                             path, line_no);
                    fclose(f);
                    return -1;
                }
            }
            if (ins->kind == FGIR_CALL || ins->kind == FGIR_JUMP) {
                parse_call_extras(ins);
            }
            if (ins->kind == FGIR_FOREACH) {
                parse_foreach_extras(ins);
            }
            if (ins->kind == FGIR_FOR) {
                parse_for_extras(ins);
            }
            if (ins->kind == FGIR_WHILE || ins->kind == FGIR_DOWHILE) {
                parse_while_extras(ins);
            }
            if (ins->kind == FGIR_LOOP) {
                parse_loop_keyword_extras(ins);
            }
            if (ins->kind == FGIR_IO) {
                parse_io_bind(ins);
            }

            /* A literal #: binds the immediately following indented source block.
             * Guard instructions also accept an indented local #or handler. */
            {
                const char *kind = NULL;
                int wants_local = 0;
                int required = 0;
                char target[FGIR_MAX_LABEL];
                target[0] = '\0';
                if (ins->kind == FGIR_FOR && strcmp(ins->foreach_block, "#:") == 0) {
                    kind = "for"; wants_local = required = 1;
                } else if (ins->kind == FGIR_FOREACH && strcmp(ins->foreach_block, "#:") == 0) {
                    kind = "foreach"; wants_local = required = 1;
                } else if (ins->kind == FGIR_WHILE &&
                           (strcmp(ins->foreach_block, "#:") == 0 || ins->foreach_block[0] == '\0')) {
                    /* Single-arg while(cond) uses an indented local body; do not treat it as
                     * an infrastructure-panic handler. */
                    kind = "while"; wants_local = required = 1;
                } else if (ins->kind == FGIR_DOWHILE &&
                           (strcmp(ins->foreach_block, "#:") == 0 || ins->foreach_block[0] == '\0')) {
                    kind = "dowhile"; wants_local = required = 1;
                } else if (ins->kind == FGIR_LOOP &&
                           (strcmp(ins->foreach_block, "#:") == 0 || ins->foreach_block[0] == '\0')) {
                    kind = "loop"; wants_local = required = 1;
                } else if ((ins->kind == FGIR_CALL || ins->kind == FGIR_JUMP) &&
                           strcmp(ins->call_target, "#:") == 0) {
                    kind = ins->kind == FGIR_CALL ? "call" : "jump";
                    wants_local = required = 1;
                } else if (ins->kind == FGIR_GUARD || ins->line_mod == FGIR_LINE_MOD_TILDE) {
                    kind = "guard"; wants_local = 1;
                } else {
                    /* Any ordinary instruction may own an indented infrastructure-panic handler. */
                    kind = "panic"; wants_local = 1;
                }
                if (wants_local) {
                    if (!kind || strcmp(kind, "panic") != 0) local_serial++;
                    if (kind && strcmp(kind, "guard") == 0) {
                        char suffix[72];
                        const char *owner = b->label;
                        size_t owner_len;
                        size_t suffix_len;
                        if (ins->line_label[0] && flat_label_is_or_handler(b->label)) {
                            /* Nested #or handlers can use the existing short alias form. */
                            snprintf(target, sizeof target, "#or.%s", ins->line_label);
                        } else {
                            snprintf(suffix, sizeof suffix, ".%s",
                                     ins->line_label[0] ? ins->line_label : "");
                            if (!ins->line_label[0]) {
                                snprintf(suffix, sizeof suffix, ".%d", ins->index);
                            }
                            owner_len = strlen(owner);
                            suffix_len = strlen(suffix);
                            if (owner_len + 4u + suffix_len >= sizeof target) {
                                snprintf(err, err_size, "%s:%d: owner block label is too long for a local #or handler", path, line_no);
                                fclose(f);
                                return -1;
                            }
                            memcpy(target, "#or.", 4);
                            memcpy(target + 4, owner, owner_len);
                            memcpy(target + 4 + owner_len, suffix, suffix_len + 1);
                        }
                    } else if (kind && strcmp(kind, "panic") == 0) {
                        char suffix[72];
                        const char *owner = b->label;
                        size_t owner_len;
                        size_t suffix_len;
                        if (ins->line_label[0] && strncmp(owner, "#panic.", 7) == 0) {
                            snprintf(target, sizeof target, "#panic.%s", ins->line_label);
                        } else {
                            snprintf(suffix, sizeof suffix, ".%s",
                                     ins->line_label[0] ? ins->line_label : "");
                            if (!ins->line_label[0]) snprintf(suffix, sizeof suffix, ".%d", ins->index);
                            owner_len = strlen(owner);
                            suffix_len = strlen(suffix);
                            if (owner_len + 8u + suffix_len >= sizeof target) {
                                snprintf(err, err_size, "%s:%d: owner block label is too long for a local panic handler", path, line_no);
                                fclose(f);
                                return -1;
                            }
                            memcpy(target, "#panic.", 7);
                            memcpy(target + 7, owner, owner_len);
                            memcpy(target + 7 + owner_len, suffix, suffix_len + 1);
                        }
                    } else {
                        int attempts = 0;
                        snprintf(target, sizeof target, "#local_%d_%s", local_serial, kind);
                        while (block_label_exists(out, target) && attempts < FGIR_MAX_BLOCKS) {
                            local_serial++;
                            snprintf(target, sizeof target, "#local_%d_%s", local_serial, kind);
                            attempts++;
                        }
                        if (block_label_exists(out, target)) {
                            snprintf(err, err_size, "%s:%d: cannot generate unique local block label", path, line_no);
                            fclose(f);
                            return -1;
                        }
                        if (ins->kind == FGIR_FOR || ins->kind == FGIR_FOREACH || ins->kind == FGIR_WHILE ||
                            ins->kind == FGIR_DOWHILE || ins->kind == FGIR_LOOP) {
                            snprintf(ins->foreach_block, sizeof ins->foreach_block, "%s", target);
                            replace_local_token(ins->text, target);
                        } else {
                            snprintf(ins->call_target, sizeof ins->call_target, "%s", target);
                            replace_local_token(ins->text, target);
                        }
                    }
                    pending_local = 1;
                    pending_required = required;
                    pending_terminate_on_end = (kind && strcmp(kind, "guard") == 0);
                    pending_owner_indent = indent;
                    pending_parent_block = cur;
                    snprintf(pending_label, sizeof pending_label, "%s", target);
                }
            }
            }
            }
        }
    }
    if (pending_local && pending_required) {
        snprintf(err, err_size, "%s:%d: %s requires an indented local block", path, line_no,
                 pending_label);
        fclose(f);
        return -1;
    }
    while (local_depth > 0) {
        LocalBlockFrame *frame = &local_frames[local_depth - 1];
        if (frame->terminate_on_end &&
            append_local_block_terminator(out, frame->block_index, path, line_no,
                                          err, err_size) != 0) {
            fclose(f);
            return -1;
        }
        if (frame->require_panic_terminal &&
            validate_local_panic_terminal(out, frame->block_index, path, line_no,
                                          err, err_size) != 0) {
            fclose(f);
            return -1;
        }
        cur = frame->parent_block;
        local_depth--;
    }
    fclose(f);

    if (in_block_comment) {
        snprintf(err, err_size, "%s: unclosed block comment", path);
        return -1;
    }

    if (finish_open_def(out, open_fn_idx, path, line_no, err, err_size) != 0) {
        return -1;
    }
    if (allow_main && out->main_index < 0) {
        snprintf(err, err_size, "%s: missing #main", path);
        return -1;
    }
    if (flat_line_label_validate_unit(out, path, err, err_size) != 0) {
        return -1;
    }
    if (block_attr_pending.attr_count > 0 || block_attr_pending.jump_override_set) {
        snprintf(err, err_size, "%s: unfinished @ directive before end of file", path);
        return -1;
    }
    if (flat_fgir_expand_block_attrs(out, path, err, err_size) != 0) {
        return -1;
    }
    if (fgir_dense_unit_copy_catalog(out, &fb_cat, path, err, err_size) != 0) {
        return -1;
    }
    return 0;
}

int flat_parse_file(const char *path, FgirProgram *out, char *err, size_t err_size) {
    FlatLinkOptions opts = {0};
    return flat_link_program(path, &opts, out, NULL, err, err_size);
}

static const char *fgir_kind_name(FgirInstrKind kind) {
    switch (kind) {
    case FGIR_OK:
        return "OK";
    case FGIR_FAIL:
        return "FAIL";
    case FGIR_RETURN:
        return "RETURN";
    case FGIR_NEXT:
        return "NEXT";
    case FGIR_ASSIGN:
        return "ASSIGN";
    case FGIR_LIST_PATH_DELETE:
        return "LIST_PATH_DELETE";
    case FGIR_GUARD:
        return "GUARD";
    case FGIR_CALL:
        return "CALL";
    case FGIR_CALL_BLOCK:
        return "CALL_BLOCK";
    case FGIR_FOREACH:
        return "FOREACH";
    case FGIR_FOR:
        return "FOR";
    case FGIR_WHILE:
        return "WHILE";
    case FGIR_DOWHILE:
        return "DOWHILE";
    case FGIR_LOOP:
        return "LOOP";
    case FGIR_RAISE_PANIC:
        return "PANIC";
    case FGIR_IO:
        return "IO";
    case FGIR_FREE:
        return "FREE";
    case FGIR_FREEZE:
        return "FREEZE";
    case FGIR_PANIC_RESET:
        return "PANIC_RESET";
    case FGIR_PANIC_REASON:
        return "PANIC_REASON";
    case FGIR_PANIC_LOC:
        return "PANIC_LOC";
    case FGIR_JUMP:
        return "JUMP";
    case FGIR_FUNC_CALL:
        return "FUNC_CALL";
    case FGIR_FUNC_CALL_VM:
        return "FUNC_CALL_VM";
    default:
        return "?";
    }
}

static const char *fgir_dense_op_name(FgirDenseOp op) {
    switch (op) {
    case FGIR_DENSE_OP_AS: return "AS";
    case FGIR_DENSE_OP_NA: return "NA";
    case FGIR_DENSE_OP_GU: return "GU";
    case FGIR_DENSE_OP_FC: return "FC";
    case FGIR_DENSE_OP_CB: return "CB";
    case FGIR_DENSE_OP_JP: return "JP";
    case FGIR_DENSE_OP_LOOP: return "LOOP";
    case FGIR_DENSE_OP_PANIC: return "PANIC";
    default: return "NONE";
    }
}

static const char *fgir_dense_ref_name(FgirDenseRefKind kind) {
    switch (kind) {
    case FGIR_DENSE_REF_POOL: return "pool";
    case FGIR_DENSE_REF_SLOT: return "slot";
    case FGIR_DENSE_REF_NATIVE: return "native";
    case FGIR_DENSE_REF_DEF: return "def";
    default: return "none";
    }
}

static void fgir_dump_dense_operands(const FgirInstr *ins, FILE *out) {
    int i;
    if (!ins || ins->dense_op == FGIR_DENSE_OP_NONE) return;
    fprintf(out, "  dense=%s operands=[", fgir_dense_op_name(ins->dense_op));
    for (i = 0; i < (int)ins->dense_operand_count; i++) {
        if (i) fputc(',', out);
        fprintf(out, "%s:%u", fgir_dense_ref_name(ins->dense_operands[i].kind),
                (unsigned)ins->dense_operands[i].index);
    }
    fputc(']', out);
    if (ins->dense_operator[0]) fprintf(out, " operator=%s", ins->dense_operator);
    if (ins->dense_has_bind) {
        fprintf(out, " bind=%s:%u", fgir_dense_ref_name(ins->dense_bind.kind),
                (unsigned)ins->dense_bind.index);
    }
}

static void fgir_dump_instr_extras(const FgirInstr *ins, FILE *out) {
    switch (ins->kind) {
    case FGIR_FOREACH:
        if (ins->foreach_item[0] != '\0' || ins->foreach_block[0] != '\0') {
            fprintf(out, "  item=%s body=%s", ins->foreach_item, ins->foreach_block);
        }
        break;
    case FGIR_FOR:
        if (ins->for_limit[0] != '\0' || ins->foreach_item[0] != '\0' ||
            ins->foreach_block[0] != '\0') {
            fprintf(out, "  ntimes=%s item=%s body=%s", ins->for_limit, ins->foreach_item,
                    ins->foreach_block);
        }
        break;
    case FGIR_WHILE:
    case FGIR_DOWHILE:
        if (ins->loop_cond[0] != '\0' || ins->foreach_block[0] != '\0') {
            fprintf(out, "  cond=%s%s body=%s", ins->loop_cond,
                    ins->loop_cond_is_var ? "(var)" : "(literal)", ins->foreach_block);
        }
        break;
    case FGIR_LOOP:
        if (ins->foreach_block[0] != '\0') {
            fprintf(out, "  body=%s", ins->foreach_block);
        }
        break;
    case FGIR_CALL:
    case FGIR_JUMP:
        if (ins->call_target[0] != '\0') {
            fprintf(out, "  target=%s", ins->call_target);
        }
        if (ins->call_out[0] != '\0') {
            fprintf(out, " out=%s", ins->call_out);
        }
        break;
    case FGIR_CALL_BLOCK:
        if (ins->call_target[0] != '\0') {
            fprintf(out, "  expr=%s", ins->call_target);
        }
        if (ins->call_out[0] != '\0') {
            fprintf(out, " bind=%s", ins->call_out);
        }
        break;
    default:
        break;
    }
}

void flat_fgir_dump(const FgirProgram *prog, FILE *out) {
    int i, j;
    fprintf(out, "FGIR blocks=%d main_index=%d\n", prog->block_count, prog->main_index);
    for (i = 0; i < prog->block_count; i++) {
        const FgirBlock *b = &prog->blocks[i];
        fprintf(out, "block %s (%d instr)\n", b->label, b->instr_count);
        for (j = 0; j < b->instr_count; j++) {
            const FgirInstr *ins = &b->instr[j];
            fprintf(out, "  %d: [%s] %s", ins->index, fgir_kind_name(ins->kind), ins->text);
            fgir_dump_instr_extras(ins, out);
            fgir_dump_dense_operands(ins, out);
            fputc('\n', out);
        }
    }
}
