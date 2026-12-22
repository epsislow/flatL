#ifndef FLAT_FB_DENSE_H
#define FLAT_FB_DENSE_H

#include "fgir.h"

#define FLAT_FB_DENSE_POOL_MAX 256
#define FLAT_FB_DENSE_NATIVES_MAX 256
#define FLAT_FB_DENSE_SLOTS_MAX 256
#define FLAT_FB_DENSE_DEFS_MAX 256
#define FLAT_FB_DENSE_MAX_LINES 32

typedef enum {
    FLAT_FB_SECTION_NONE = 0,
    FLAT_FB_SECTION_POOL,
    FLAT_FB_SECTION_NATIVES,
    FLAT_FB_SECTION_SLOTS,
    FLAT_FB_SECTION_DEFS
} FlatFbSectionKind;

typedef struct {
    char pool[FLAT_FB_DENSE_POOL_MAX][FGIR_MAX_LINE];
    int pool_count;
    char natives[FLAT_FB_DENSE_NATIVES_MAX][FGIR_MAX_FUNC_NAME + 64];
    int natives_count;
    char slots[FLAT_FB_DENSE_SLOTS_MAX][64];
    int slots_count;
    char defs[FLAT_FB_DENSE_DEFS_MAX][FGIR_MAX_FUNC_NAME];
    int defs_count;
} FlatFbDenseCatalog;

void flat_fb_dense_catalog_init(FlatFbDenseCatalog *cat);

/* Build the FB-v6 compatibility payload from structured FGIR operands. Returns
 * 1 when the instruction has a structured dense representation, 0 otherwise,
 * and -1 when its unit/catalog references are inconsistent. */
int flat_fb_dense_lower_text(const FgirProgram *prog, const FgirBlock *block,
                             const FgirInstr *instr, char *out, size_t out_size);
int flat_fb_dense_lower_fc_operands(const FgirProgram *prog, const FgirBlock *block,
                                    const FgirInstr *instr, char *args, size_t args_size,
                                    char rets[FGIR_MAX_FUNC_RETURNS][64], int *ret_count);
int flat_fb_dense_lower_call_block(const FgirProgram *prog, const FgirBlock *block,
                                   const FgirInstr *instr, char *target, size_t target_size,
                                   char *bind, size_t bind_size);
/* Return structured variable bindings created by dense instructions. `count` is zero
 * for dense instructions that do not introduce a variable. Returns 1 for a valid
 * structured instruction, 0 for a non-structured instruction, and -1 on invalid refs. */
int flat_fb_dense_lower_bindings(const FgirProgram *prog, const FgirBlock *block,
                                 const FgirInstr *instr,
                                 char names[FGIR_MAX_FUNC_RETURNS][64], int *count);

/* Populate Model-B operands for an already-parsed dense instruction.
 * Returns 1 when fully represented, 0 when a legacy expression/literal requires the text path,
 * and -1 on invalid input. */
int flat_fb_dense_populate_structured(const char *line, const FlatFbDenseCatalog *cat,
                                      FgirInstr *instr, const char *path, int line_no,
                                      char *err, size_t err_size);
int flat_fb_dense_populate_structured_packet(const char *line, const FlatFbDenseCatalog *cat,
                                             FgirInstr *instrs, int instr_count,
                                             const char *path, int line_no,
                                             char *err, size_t err_size);

/* Returns 1 if line opened an @fb:* section, 0 if not @fb, -1 on error. */
int flat_fb_dense_parse_header_line(const char *line, FlatFbDenseCatalog *cat,
                                    FlatFbSectionKind *section_out, const char *path, int line_no,
                                    char *err, size_t err_size);

/* Append tokens from an indented body line to the active section. Returns 0 or -1. */
int flat_fb_dense_append_body_line(const char *body_trimmed, FlatFbDenseCatalog *cat,
                                   FlatFbSectionKind section, const char *path, int line_no,
                                   char *err, size_t err_size);

/* Expand a single `&…` source line into one or more flatL text lines. */
/* Parse a packet containing only operand-free terminal op2 segments directly to FGIR kinds.
 * Returns 1 when handled, 0 when another dense group is present, and -1 on malformed input. */
/* Parse an all-assignment packet directly into FGIR assignment instructions.
 * Returns 1 when handled, 0 when another op2 group is present, and -1 on malformed input. */
int flat_fb_dense_parse_assign_line(const char *line, const FlatFbDenseCatalog *cat,
                                    char out_lines[][FGIR_MAX_LINE], int max_out,
                                    int *out_count, const char *path, int line_no,
                                    char *err, size_t err_size);

/* Parse an all-guard packet directly into FGIR guard instructions. */
int flat_fb_dense_parse_guard_line(const char *line, const FlatFbDenseCatalog *cat,
                                   char out_lines[][FGIR_MAX_LINE], int max_out,
                                   int *out_count, const char *path, int line_no,
                                   char *err, size_t err_size);

/* Parse an all-native packet directly into FGIR IO instructions. */
int flat_fb_dense_parse_native_line(const char *line, const FlatFbDenseCatalog *cat,
                                    char out_lines[][FGIR_MAX_LINE], int max_out,
                                    int *out_count, const char *path, int line_no,
                                    char *err, size_t err_size);

/* Parse an all-function-call packet directly into FGIR_FUNC_CALL instructions. */
int flat_fb_dense_parse_func_call_line(const char *line, const FlatFbDenseCatalog *cat,
                                       FgirInstr *out_instrs, int max_out, int *out_count,
                                       const char *path, int line_no, char *err, size_t err_size);

/* Parse an all-jump packet directly into FGIR jump instructions. */
int flat_fb_dense_parse_call_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], int max_out,
                                  int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size);
int flat_fb_dense_parse_call_block_line(const char *line, const FlatFbDenseCatalog *cat,
                                        char out_lines[][FGIR_MAX_LINE], int max_out,
                                        int *out_count, const char *path, int line_no,
                                        char *err, size_t err_size);
int flat_fb_dense_parse_jump_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], int max_out,
                                  int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size);
int flat_fb_dense_parse_loop_line(const char *line, const FlatFbDenseCatalog *cat,
                                  char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                  int max_out, int *out_count, const char *path, int line_no,
                                  char *err, size_t err_size);

/* Parse all-free/all-freeze packets directly into FGIR lifecycle instructions. */
int flat_fb_dense_parse_lifecycle_line(const char *line, const FlatFbDenseCatalog *cat,
                                       char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                       int max_out, int *out_count, const char *path, int line_no,
                                       char *err, size_t err_size);

/* Parse panic packets (pn, px, pr sN, pl sN) directly into FGIR. */
int flat_fb_dense_parse_panic_line(const char *line, const FlatFbDenseCatalog *cat,
                                   char out_lines[][FGIR_MAX_LINE], FgirInstrKind *kinds,
                                   int max_out, int *out_count, const char *path, int line_no,
                                   char *err, size_t err_size);

int flat_fb_dense_parse_terminal_line(const char *line, FgirInstrKind *kinds, int max_kinds,
                                      int *kind_count, const char *path, int line_no,
                                      char *err, size_t err_size);

int flat_fb_dense_split_packet(const char *line, char out_lines[][FGIR_MAX_LINE],
                               int max_out, int *out_count, const char *path,
                               int line_no, char *err, size_t err_size);

int flat_fb_dense_expand_line(const char *line, const FlatFbDenseCatalog *cat, char out_lines[][FGIR_MAX_LINE],
                              int max_out, int *out_count, const char *path, int line_no, char *err,
                              size_t err_size);

#endif