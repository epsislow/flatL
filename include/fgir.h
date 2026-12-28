#ifndef FLAT_FGIR_H
#define FLAT_FGIR_H

#include "flat_runtime_limits.h"

#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

#define FGIR_MAX_LABEL 128
#define FGIR_MAX_FUNCTIONS 256
#define FGIR_MAX_FUNC_PARAMS 16
#define FGIR_MAX_FUNC_RETURNS 8
#define FGIR_MAX_FUNC_NAME 64
#define FGIR_MAX_LINE 512
#define FGIR_MAX_BLOCKS 1024
#define FGIR_MAX_INSTR 8192
#define FGIR_MAX_PARAMS 8
#define FGIR_MAX_OPTIONAL_NATIVES 32
#define FGIR_MAX_NATIVE_UNITS 32
#define FGIR_NATIVE_MODULE_LEN 64
#define FGIR_NATIVE_ALIAS_LEN 64

#define FGIR_SCHEMA_MAX 64
#define FGIR_SCHEMA_NAME_MAX 63
#define FGIR_SCHEMA_FIELD_MAX 128
#define FGIR_SCHEMA_TYPE_SPEC_MAX 63
#define FGIR_OBJ_KEY_MAX 127
#define FGIR_DENSE_MAX_OPERANDS (1 + FGIR_MAX_FUNC_PARAMS + FGIR_MAX_FUNC_RETURNS)
#define FGIR_DENSE_MAX_UNITS 33 /* main source plus up to FGIR_MAX_NATIVE_UNITS modules */
#define FGIR_DENSE_MAX_ENTRY_LEN FGIR_MAX_LINE

/* Model B: dense references are typed indices into a catalog owned by one source unit. */
typedef enum {
    FGIR_DENSE_REF_NONE = 0,
    FGIR_DENSE_REF_POOL,
    FGIR_DENSE_REF_SLOT,
    FGIR_DENSE_REF_NATIVE,
    FGIR_DENSE_REF_DEF
} FgirDenseRefKind;

typedef enum {
    FGIR_DENSE_OP_NONE = 0,
    FGIR_DENSE_OP_AS,
    FGIR_DENSE_OP_NA,
    FGIR_DENSE_OP_GU,
    FGIR_DENSE_OP_FC,
    FGIR_DENSE_OP_CB,
    FGIR_DENSE_OP_JP,
    FGIR_DENSE_OP_LOOP,
    FGIR_DENSE_OP_PANIC
} FgirDenseOp;

typedef struct {
    FgirDenseRefKind kind;
    uint32_t index;
} FgirDenseOperand;

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} FgirDenseTable;

typedef struct {
    char source_path[FGIR_MAX_LINE];
    FgirDenseTable pool;
    FgirDenseTable slots;
    FgirDenseTable natives;
    FgirDenseTable defs;
} FgirDenseUnit;

typedef struct {
    char name[FGIR_SCHEMA_NAME_MAX + 1];
    int field_count;
    char field_keys[FGIR_SCHEMA_FIELD_MAX][FGIR_OBJ_KEY_MAX + 1];
    char field_specs[FGIR_SCHEMA_FIELD_MAX][FGIR_SCHEMA_TYPE_SPEC_MAX + 1];
} FgirSchemaDecl;

typedef struct {
    char module[FGIR_NATIVE_MODULE_LEN];
    char alias[FGIR_NATIVE_ALIAS_LEN];
} FlatOptionalNativeDecl;

typedef enum {
    FGIR_OK,
    FGIR_FAIL,
    FGIR_RETURN,
    FGIR_NEXT,
    FGIR_ASSIGN,
    FGIR_LIST_PATH_DELETE,
    FGIR_GUARD,
    FGIR_CALL,
    FGIR_CALL_BLOCK,
    FGIR_FOREACH,
    FGIR_FOR,
    FGIR_WHILE,
    FGIR_DOWHILE,
    FGIR_LOOP,
    FGIR_RAISE_PANIC,
    FGIR_IO,
    FGIR_FREE,
    FGIR_FREEZE,
    FGIR_PANIC_RESET,
    FGIR_PANIC_REASON,
    FGIR_PANIC_LOC,
    FGIR_JUMP,
    FGIR_FUNC_CALL,
    FGIR_FUNC_CALL_VM
} FgirInstrKind;

typedef enum {
    FGIR_LINE_MOD_NONE = 0,
    FGIR_LINE_MOD_Q = 1,
    FGIR_LINE_MOD_TILDE = 2
} FgirLineMod;

typedef struct {
    FgirInstrKind kind;
    /* Set only for Model-B dense instructions. Indices are scoped by the owning block's unit. */
    FgirDenseOp dense_op;
    uint8_t dense_operand_count;
    /* FC partitions the operand vector as [DEF, args..., results...]. */
    uint8_t dense_arg_count;
    uint8_t dense_result_count;
    FgirDenseOperand dense_operands[FGIR_DENSE_MAX_OPERANDS];
    /* Optional result binding for dense `na` and `cb` instructions. */
    uint8_t dense_has_bind;
    FgirDenseOperand dense_bind;
    /* Comparison token for dense GU (`==`, `!=`, `<`, `>`, `<=`, `>=`). */
    char dense_operator[3];
    char text[FGIR_MAX_LINE];
    FgirLineMod line_mod;
    int index; /* 1-based within block */
    char call_target[FGIR_MAX_LABEL];
    char call_out[64];
    char foreach_item[64];
    char foreach_block[FGIR_MAX_LABEL];
    char for_limit[64];
    char loop_cond[FGIR_MAX_LINE];
    uint8_t loop_cond_is_var;
    char line_label[64];
    char func_name[FGIR_MAX_FUNC_NAME];
    char func_args[FGIR_MAX_LINE];
    char func_ret[FGIR_MAX_LINE];
    int func_ret_count;
    char func_rets[FGIR_MAX_FUNC_RETURNS][64];
    uint8_t func_call_has_tag_section;
    char func_call_tag_expr[FGIR_MAX_LINE];
    int func_resolved_index;
    uint8_t func_call_dynamic_tag;
    /* When non-zero, PLIN / #panic handler lookup uses this 1-based instr index in the
     * same block (guard-native comparison sugar assigns point at the final guard). */
    int sugar_panic_share_index;
} FgirInstr;

typedef struct {
    FlatOptionalNativeDecl decls[FGIR_MAX_OPTIONAL_NATIVES];
    int decl_count;
} FgirNativeUnit;

typedef struct {
    uint8_t is_post;
    char pattern[FGIR_MAX_LINE];
    char target[FGIR_MAX_LABEL];
} FgirBlockAttr;

#define FGIR_MAX_BLOCK_ATTRS 32

typedef struct {
    char label[FGIR_MAX_LABEL];
    char params[FGIR_MAX_PARAMS][64];
    int param_count;
    FgirInstr *instr; /* owned; capacity grows up to FGIR_MAX_INSTR */
    int instr_count;
    int instr_capacity;
    int native_unit_index;
    int dense_unit_index; /* catalog index for dense operands; 0 is the main source unit */
    int32_t jump_block_max_override; /* -1 inherit global; 0+ per-block limit (0 = unlimited) */
    FgirBlockAttr attrs[FGIR_MAX_BLOCK_ATTRS];
    int attr_count;
} FgirBlock;

typedef struct {
    char name[FGIR_MAX_FUNC_NAME];
    char impl_label[FGIR_MAX_LABEL];
    char return_name[64];
    int return_count;
    char return_names[FGIR_MAX_FUNC_RETURNS][64];
    char params[FGIR_MAX_FUNC_PARAMS][64];
    int param_count;
    uint8_t param_has_type[FGIR_MAX_FUNC_PARAMS];
    char param_type_spec[FGIR_MAX_FUNC_PARAMS][48];
    uint8_t return_has_type;
    char return_type_spec[48];
    uint8_t return_has_type_arr[FGIR_MAX_FUNC_RETURNS];
    char return_type_spec_arr[FGIR_MAX_FUNC_RETURNS][48];
    char executor_label[FGIR_MAX_LABEL];
    uint32_t func_vcx_slots;
    int is_global_executor;
    int call_via_vm; /* 1 = OP_CALL_FUNCTION at call sites (func:callVM 1 zone) */
    uint8_t def_tag_has_section;
    char def_tag_expr[FGIR_MAX_LINE];
    char def_tag_canonical[256];
} FgirFunction;

typedef struct {
    FgirBlock *blocks; /* owned; capacity grows up to FGIR_MAX_BLOCKS */
    int block_count;
    int block_capacity;
    int main_index;
    FgirNativeUnit *native_units; /* owned; capacity grows up to FGIR_MAX_NATIVE_UNITS */
    int native_unit_count;
    int native_unit_capacity;
    FlatOptionalNativeDecl *optional_natives; /* owned; capacity grows up to FGIR_MAX_OPTIONAL_NATIVES */
    int optional_native_count;
    int optional_native_capacity;
    FgirFunction *functions; /* owned; capacity grows up to FGIR_MAX_FUNCTIONS */
    int function_count;
    int function_capacity;
    char default_executor[FGIR_MAX_LABEL];
    int func_var_slots_manual; /* -1 = auto */
    int func_call_vm; /* header func:callVM for following defs */
    int mod_id_set;
    char mod_id[64];
    int export_count;
    char (*exports)[FGIR_MAX_FUNC_NAME]; /* owned; capacity grows up to FGIR_MAX_FUNCTIONS */
    int export_capacity;
    FgirDenseUnit *dense_units; /* owned; one catalog per source unit */
    int dense_unit_count;
    int dense_unit_capacity;
    FgirSchemaDecl *schemas; /* owned; capacity grows up to FGIR_SCHEMA_MAX */
    int schema_count;
    int schema_capacity;
    uint32_t jump_block_max_global; /* 0 = unlimited */
    int jump_block_max_global_set;
    FlatRuntimeLimits runtime_limits;
    uint8_t runtime_limits_mask;
} FgirProgram;

/* FGIR owns dynamically allocated block, instruction, function, schema, native-unit, export and optional-native arrays.
 * Zero-initialize a program before first use and release it with flat_fgir_free(). */
void flat_fgir_free(FgirProgram *prog);
int flat_fgir_reserve_blocks(FgirProgram *prog, size_t capacity);
int flat_fgir_reserve_instr(FgirBlock *block, size_t capacity);
int flat_fgir_reserve_schemas(FgirProgram *prog, size_t capacity);
int flat_fgir_reserve_dense_units(FgirProgram *prog, size_t capacity);
int flat_fgir_dense_table_append(FgirDenseTable *table, const char *value);
void flat_fgir_dense_table_free(FgirDenseTable *table);
int flat_fgir_reserve_functions(FgirProgram *prog, size_t capacity);
int flat_fgir_reserve_native_units(FgirProgram *prog, size_t capacity);
int flat_fgir_reserve_exports(FgirProgram *prog, size_t capacity);
int flat_fgir_reserve_optional_natives(FgirProgram *prog, size_t capacity);
int flat_fgir_block_clone(FgirBlock *dst, const FgirBlock *src);

int flat_parse_free_varname(const char *line, char *var_out, size_t var_sz);
int flat_parse_freeze_varname(const char *line, char *var_out, size_t var_sz);
int flat_parse_panic_reset_line(const char *line);
int flat_parse_panic_reason_bind(const char *line, char *var_out, size_t var_sz);
int flat_parse_panic_loc_bind(const char *line, char *var_out, size_t var_sz);
int flat_parse_unit(const char *path, int allow_main, FgirProgram *out, char *err, size_t err_size);
int flat_parse_file(const char *path, FgirProgram *out, char *err, size_t err_size);
void flat_fgir_dump(const FgirProgram *prog, FILE *out);
int flat_compile_fgir(const FgirProgram *prog, const char *out_path, char *err, size_t err_size);

#endif
