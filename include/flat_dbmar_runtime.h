#ifndef FLAT_DBMAR_RUNTIME_H
#define FLAT_DBMAR_RUNTIME_H
#include <stdint.h>
#include <stddef.h>
#include "flat_value.h"
#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
#include <mysql.h>
#endif

#define FLAT_DBMAR_MAX_CONNECTIONS 64
#define FLAT_DBMAR_MAX_STATEMENTS 128
#define FLAT_DBMAR_MAX_PARAMS 256

typedef struct FlatDbmarEntry {
    uint32_t id;
#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
    MYSQL *mysql;
#else
    void *mysql;
#endif
    /* Snapshot the last operation count; result draining may change the
     * connection-level mysql_affected_rows() state. */
    uint64_t affected_rows;
} FlatDbmarEntry;

typedef struct FlatDbmarStatementEntry {
    uint32_t id;
    uint32_t db_id;
#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
    MYSQL_STMT *stmt;
    MYSQL_RES *meta;
#else
    void *stmt;
    void *meta;
#endif
    unsigned int field_count;
    unsigned int param_count;
    int executed;
    int eof;
    int has_row;
    int slot_index;
    /* Private, statement-owned parameter binding storage. */
    void *bind_state;
} FlatDbmarStatementEntry;

typedef struct FlatDbmarRuntime {
    FlatDbmarEntry entries[FLAT_DBMAR_MAX_CONNECTIONS];
    FlatDbmarStatementEntry statements[FLAT_DBMAR_MAX_STATEMENTS];
    uint32_t next_id;
    uint32_t next_statement_id;
    char last_error_message[1024];
    unsigned int last_error_code;
    int last_error_valid;
} FlatDbmarRuntime;

void flat_dbmar_library_init(void);
void flat_dbmar_runtime_init(FlatDbmarRuntime *rt);
void flat_dbmar_runtime_destroy(FlatDbmarRuntime *rt);

int flat_dbmar_open(FlatDbmarRuntime *rt, const char *dsn, uint32_t *out_id, char *err,
                    unsigned long err_sz);
int flat_dbmar_close(FlatDbmarRuntime *rt, uint32_t id, char *err, unsigned long err_sz);
int flat_dbmar_exec(FlatDbmarRuntime *rt, uint32_t id, const char *sql, char *err,
                    unsigned long err_sz);
int flat_dbmar_prepare(FlatDbmarRuntime *rt, uint32_t db_id, const char *sql,
                         uint32_t *out_id, char *err, unsigned long err_sz);
int flat_dbmar_bind(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, const FlatValue *value,
                    const FlatStringPool *pool, char *err, unsigned long err_sz);
int flat_dbmar_step(FlatDbmarRuntime *rt, uint32_t stmt_id, int *has_row, char *err,
                    unsigned long err_sz);
int flat_dbmar_column(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                      FlatStringPool *pool, char *err, unsigned long err_sz);
int flat_dbmar_finalize(FlatDbmarRuntime *rt, uint32_t stmt_id, char *err, unsigned long err_sz);
int flat_dbmar_column_count(FlatDbmarRuntime *rt, uint32_t stmt_id, int *out_count, char *err,
                            unsigned long err_sz);
int flat_dbmar_column_name(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                           FlatStringPool *pool, char *err, unsigned long err_sz);
int flat_dbmar_column_names(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                            FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_row(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                   FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_row_obj(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                       FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_affected_rows(FlatDbmarRuntime *rt, uint32_t db_id, unsigned long long *out_rows,
                             char *err, unsigned long err_sz);
int flat_dbmar_last_insert_id(FlatDbmarRuntime *rt, uint32_t db_id, unsigned long long *out_id,
                              char *err, unsigned long err_sz);

#endif