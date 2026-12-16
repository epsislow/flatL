#include "flat_block_attr.h"

#include "flat_ascii.h"
#include "flat_jump_block.h"
#include "flat_str.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void flat_block_attr_pending_init(FlatBlockAttrPending *pending) {
    if (!pending) {
        return;
    }
    memset(pending, 0, sizeof *pending);
}

static int parse_quoted_pattern(const char *start, char *out, size_t out_sz, const char **end_out) {
    char quote;
    const char *p = start;
    size_t len = 0;

    if (!start || !out || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    quote = *p;
    if (quote != '\'' && quote != '"') {
        return -1;
    }
    p++;
    while (*p && *p != quote) {
        if (len + 1 >= out_sz) {
            return -1;
        }
        if (*p == '\\' && p[1]) {
            p++;
        }
        out[len++] = *p++;
    }
    if (*p != quote) {
        return -1;
    }
    p++;
    out[len] = '\0';
    if (end_out) {
        *end_out = p;
    }
    return 0;
}

static int parse_call_attr(const char *rest, int is_post, FlatBlockAttrPending *pending,
                           char *err, size_t err_size) {
    const char *p = rest;
    char pattern[FGIR_MAX_LINE];
    char target[FGIR_MAX_LABEL];
    FgirBlockAttr *slot;

    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '(') {
        snprintf(err, err_size, "expected '(' after @call:%s", is_post ? "post" : "pre");
        return -1;
    }
    p++;
    if (parse_quoted_pattern(p, pattern, sizeof pattern, &p) != 0) {
        snprintf(err, err_size, "expected string pattern in @call:%s(...)", is_post ? "post" : "pre");
        return -1;
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != ')') {
        snprintf(err, err_size, "expected ')' after @call:%s pattern", is_post ? "post" : "pre");
        return -1;
    }
    p++;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '#') {
        snprintf(err, err_size, "expected block label after @call:%s(...)", is_post ? "post" : "pre");
        return -1;
    }
    snprintf(target, sizeof target, "%s", p);
    {
        char *sp = strchr(target, ' ');
        char *tab = strchr(target, '\t');
        if (sp) {
            *sp = '\0';
        }
        if (tab && (tab < sp || !sp)) {
            *tab = '\0';
        }
    }
    if (pending->attr_count >= FGIR_MAX_BLOCK_ATTRS) {
        snprintf(err, err_size, "too many @ directives on one block");
        return -1;
    }
    slot = &pending->attrs[pending->attr_count++];
    slot->is_post = (uint8_t)(is_post ? 1 : 0);
    snprintf(slot->pattern, sizeof slot->pattern, "%s", pattern);
    snprintf(slot->target, sizeof slot->target, "%s", target);
    return 0;
}

int flat_block_attr_parse_line(const char *line, FlatBlockAttrPending *pending, const char *path,
                               int line_no, char *err, size_t err_size) {
    const char *p;
    uint32_t jbmax;
    int jr;

    (void)path;
    (void)line_no;
    if (!line || !pending) {
        return 0;
    }
    p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '@') {
        return 0;
    }
    p++;
    if (strncmp(p, "jump:blockMax", 13) == 0 &&
        (p[13] == '\0' || flat_ascii_is_space((unsigned char)p[13]))) {
        if (pending->jump_override_set) {
            snprintf(err, err_size, "duplicate @jump:blockMax before block");
            return -1;
        }
        jr = flat_parse_jump_block_max_directive(p, &jbmax, err, err_size);
        if (jr < 0) {
            return -1;
        }
        if (jr == 0) {
            snprintf(err, err_size, "bad @jump:blockMax");
            return -1;
        }
        pending->jump_block_max_override = jbmax;
        pending->jump_override_set = 1;
        return 1;
    }
    if (strncmp(p, "call:pre", 8) == 0 &&
        (p[8] == '(' || flat_ascii_is_space((unsigned char)p[8]))) {
        p += 8;
        if (parse_call_attr(p, 0, pending, err, err_size) != 0) {
            return -1;
        }
        return 1;
    }
    if (strncmp(p, "call:post", 9) == 0 &&
        (p[9] == '(' || flat_ascii_is_space((unsigned char)p[9]))) {
        p += 9;
        if (parse_call_attr(p, 1, pending, err, err_size) != 0) {
            return -1;
        }
        return 1;
    }
    snprintf(err, err_size, "unknown @ directive");
    return -1;
}

void flat_block_attr_pending_apply(FlatBlockAttrPending *pending, FgirBlock *block) {
    int i;

    if (!pending || !block) {
        return;
    }
    if (pending->jump_override_set) {
        block->jump_block_max_override = (int32_t)pending->jump_block_max_override;
    }
    for (i = 0; i < pending->attr_count; i++) {
        if (block->attr_count >= FGIR_MAX_BLOCK_ATTRS) {
            break;
        }
        block->attrs[block->attr_count++] = pending->attrs[i];
    }
    flat_block_attr_pending_init(pending);
}

static int block_label_exists(const FgirProgram *prog, const char *label) {
    int i;

    for (i = 0; i < prog->block_count; i++) {
        if (strcmp(prog->blocks[i].label, label) == 0) {
            return 1;
        }
    }
    return 0;
}

static void init_call_instr(FgirInstr *ins, const char *target) {
    memset(ins, 0, sizeof *ins);
    snprintf(ins->text, sizeof ins->text, "call %s", target);
    ins->kind = FGIR_CALL;
    snprintf(ins->call_target, sizeof ins->call_target, "%s", target);
}

static int instr_line_matches(const FgirInstr *ins, const char *pattern) {
    const char *line;

    if (!ins || !pattern || pattern[0] == '\0') {
        return 0;
    }
    line = ins->text;
    if (strcmp(pattern, "OK") == 0 || strcmp(pattern, "FAIL") == 0 ||
        strcmp(pattern, "return") == 0 || strcmp(pattern, "next") == 0) {
        return strcmp(line, pattern) == 0;
    }
    return strstr(line, pattern) != NULL;
}

static int rebuild_block_instr(FgirBlock *block, FgirInstr *merged, int merged_count) {
    if (flat_fgir_reserve_instr(block, (size_t)merged_count) != 0) {
        return -1;
    }
    memcpy(block->instr, merged, (size_t)merged_count * sizeof *merged);
    block->instr_count = merged_count;
    return 0;
}

static int expand_one_block(FgirProgram *prog, int bi, const char *path, char *err, size_t err_size) {
    FgirBlock *block = &prog->blocks[bi];
    FgirInstr *merged = NULL;
    int merged_cap = 0;
    int merged_count = 0;
    int i, a;

    if (block->attr_count <= 0) {
        return 0;
    }

    for (a = 0; a < block->attr_count; a++) {
        if (!block_label_exists(prog, block->attrs[a].target)) {
            snprintf(err, err_size, "%s: @call references unknown block %s on %s", path,
                     block->attrs[a].target, block->label);
            return -1;
        }
    }

    merged_cap = block->instr_count + block->instr_count * block->attr_count + block->attr_count;
    if (merged_cap > FGIR_MAX_INSTR) {
        snprintf(err, err_size, "%s: block %s too large after @ expansion", path, block->label);
        return -1;
    }
    merged = (FgirInstr *)calloc((size_t)merged_cap, sizeof *merged);
    if (!merged) {
        snprintf(err, err_size, "out of memory expanding @ directives");
        return -1;
    }

    for (i = 0; i < block->instr_count; i++) {
        const FgirInstr *src = &block->instr[i];

        for (a = 0; a < block->attr_count; a++) {
            const FgirBlockAttr *attr = &block->attrs[a];
            if (!attr->is_post && instr_line_matches(src, attr->pattern)) {
                if (merged_count >= merged_cap) {
                    free(merged);
                    return -1;
                }
                init_call_instr(&merged[merged_count], attr->target);
                merged[merged_count].index = merged_count + 1;
                merged_count++;
            }
        }
        if (merged_count >= merged_cap) {
            free(merged);
            return -1;
        }
        merged[merged_count++] = *src;
        merged[merged_count - 1].index = merged_count;
        for (a = 0; a < block->attr_count; a++) {
            const FgirBlockAttr *attr = &block->attrs[a];
            if (attr->is_post && instr_line_matches(src, attr->pattern)) {
                if (merged_count >= merged_cap) {
                    free(merged);
                    return -1;
                }
                init_call_instr(&merged[merged_count], attr->target);
                merged[merged_count].index = merged_count + 1;
                merged_count++;
            }
        }
    }

    if (rebuild_block_instr(block, merged, merged_count) != 0) {
        free(merged);
        snprintf(err, err_size, "out of memory writing expanded block %s", block->label);
        return -1;
    }
    block->attr_count = 0;
    free(merged);
    return 0;
}

int flat_fgir_expand_block_attrs(FgirProgram *prog, const char *path, char *err, size_t err_size) {
    int bi;

    if (!prog) {
        return -1;
    }
    for (bi = 0; bi < prog->block_count; bi++) {
        if (expand_one_block(prog, bi, path, err, err_size) != 0) {
            return -1;
        }
    }
    return 0;
}