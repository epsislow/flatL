#ifndef FLAT_BLOCK_ATTR_H
#define FLAT_BLOCK_ATTR_H

#include "fgir.h"

typedef struct {
    FgirBlockAttr attrs[FGIR_MAX_BLOCK_ATTRS];
    int attr_count;
    int jump_override_set;
    uint32_t jump_block_max_override;
} FlatBlockAttrPending;

void flat_block_attr_pending_init(FlatBlockAttrPending *pending);

/* Parse one @ line. Returns 1 if consumed, 0 if not an @ line, -1 on error. */
int flat_block_attr_parse_line(const char *line, FlatBlockAttrPending *pending, const char *path,
                               int line_no, char *err, size_t err_size);

/* Move pending metadata onto a newly opened block. */
void flat_block_attr_pending_apply(FlatBlockAttrPending *pending, FgirBlock *block);

/* After parsing a unit: insert generated call instructions. */
int flat_fgir_expand_block_attrs(FgirProgram *prog, const char *path, char *err, size_t err_size);

#endif