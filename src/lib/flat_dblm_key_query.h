#ifndef FLAT_DBLM_KEY_QUERY_H
#define FLAT_DBLM_KEY_QUERY_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    FLAT_DBLM_KQ_AND,
    FLAT_DBLM_KQ_OR,
    FLAT_DBLM_KQ_NOT,
    FLAT_DBLM_KQ_EXISTS,
    FLAT_DBLM_KQ_BOOL,
    FLAT_DBLM_KQ_INT_CMP,
    FLAT_DBLM_KQ_INT_BETWEEN,
    FLAT_DBLM_KQ_STRING_CMP
} FlatDblmKeyQueryNodeKind;

typedef enum {
    FLAT_DBLM_KQ_EQ,
    FLAT_DBLM_KQ_NE,
    FLAT_DBLM_KQ_GT,
    FLAT_DBLM_KQ_GE,
    FLAT_DBLM_KQ_LT,
    FLAT_DBLM_KQ_LE
} FlatDblmKeyQueryCompare;

typedef struct {
    FlatDblmKeyQueryNodeKind kind;
    int left;
    int right;
    char *field;
    FlatDblmKeyQueryCompare compare;
    int boolean_value;
    int64_t integer_value;
    int64_t integer_upper;
    char *string_value;
} FlatDblmKeyQueryNode;

typedef struct {
    FlatDblmKeyQueryNode *nodes;
    size_t count;
    size_t capacity;
    int root;
} FlatDblmKeyQuery;

/* Parses a Key Tags expression into an owned AST. On failure, err receives
 * a stable syntax reason with the byte offset. The caller must destroy AST. */
int flat_dblm_key_query_parse(const char *expression, FlatDblmKeyQuery *out,
                              char *err, size_t err_size);
void flat_dblm_key_query_destroy(FlatDblmKeyQuery *query);

#endif
