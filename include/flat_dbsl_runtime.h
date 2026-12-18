#ifndef FLAT_DBSL_RUNTIME_H
#define FLAT_DBSL_RUNTIME_H
#include <stdint.h>
#include <stddef.h>
#include <sqlite3.h>
#include "flat_value.h"
#define FLAT_DBSL_MAX_CONNECTIONS 64
#define FLAT_DBSL_MAX_STATEMENTS 128
#define FLAT_DBSL_PROJECT_PATH_NAME_MAX 512
typedef struct FlatDbslEntry { uint32_t id; sqlite3 *db; char memory_name[128]; } FlatDbslEntry;
typedef struct FlatDbslStatementEntry { uint32_t id; uint32_t db_id; sqlite3_stmt *stmt; } FlatDbslStatementEntry;
typedef struct FlatDbslRuntime {
    FlatDbslEntry entries[FLAT_DBSL_MAX_CONNECTIONS];
    FlatDbslStatementEntry statements[FLAT_DBSL_MAX_STATEMENTS];
    uint32_t next_id;
    uint32_t next_statement_id;
    /* Last diagnostic produced directly by SQLite open/close operations. */
    char last_error_message[1024];
    int last_error_code;
    int last_error_extended_code;
    int last_error_valid;
} FlatDbslRuntime;
void flat_dbsl_runtime_init(FlatDbslRuntime *rt);
/* WASM host hook: prefix relative project paths with a private DB workspace. */
int flat_dbsl_set_path_prefix(const char *prefix);
/* WASM project-filesystem overlay for explicitly tagged SQLite project assets. */
int flat_dbsl_clear_project_paths(void);
int flat_dbsl_register_project_path(const char *path);
int flat_dbsl_unregister_project_path(const char *path);
int flat_dbsl_resolve_project_path(const char *path, char *out, size_t out_sz);
int flat_dbsl_project_path_is_open(const char *path);
/* Exclusive lease shared by DBSL connections and file.* handles in WASM. */
int flat_dbsl_project_path_file_open(const char *path);
void flat_dbsl_project_path_file_close(const char *path);
int flat_dbsl_project_path_is_file_open(const char *path);
int flat_dbsl_project_dir_has_children(const char *path);
/* Append existing SQLite children to names[0..*out_n), deduplicating by name. */
int flat_dbsl_project_fs_merge_dir(const char *path,
                                  char names[][FLAT_DBSL_PROJECT_PATH_NAME_MAX],
                                  int max, int *out_n);
void flat_dbsl_runtime_destroy(FlatDbslRuntime *rt);
/* WASM named-memory snapshot bridge. */
int flat_dbsl_named_memory_stage(const char *name, const void *bytes, size_t size);
int flat_dbsl_named_memory_snapshot_count(void);
int flat_dbsl_named_memory_snapshot_name(int index, char *out, size_t out_sz);
size_t flat_dbsl_named_memory_snapshot_size(int index);
int flat_dbsl_named_memory_snapshot_copy(int index, void *out, size_t out_sz);
void flat_dbsl_named_memory_snapshot_clear(void);
int flat_dbsl_open(FlatDbslRuntime *rt, const char *path, uint32_t *out_id, char *err, unsigned long err_sz);
int flat_dbsl_close(FlatDbslRuntime *rt, uint32_t id, char *err, unsigned long err_sz);
int flat_dbsl_exec(FlatDbslRuntime *rt, uint32_t id, const char *sql, char *err, unsigned long err_sz);
int flat_dbsl_prepare(FlatDbslRuntime *rt, uint32_t db_id, const char *sql,
                      uint32_t *out_id, char *err, unsigned long err_sz);
int flat_dbsl_bind(FlatDbslRuntime *rt, uint32_t stmt_id, int index,
                   const FlatValue *value, const FlatStringPool *pool,
                   char *err, unsigned long err_sz);
int flat_dbsl_step(FlatDbslRuntime *rt, uint32_t stmt_id, int *has_row,
                   char *err, unsigned long err_sz);
int flat_dbsl_column(FlatDbslRuntime *rt, uint32_t stmt_id, int index,
                     FlatValue *out, FlatStringPool *pool,
                     char *err, unsigned long err_sz);
int flat_dbsl_finalize(FlatDbslRuntime *rt, uint32_t stmt_id, char *err, unsigned long err_sz);
int flat_dbsl_column_count(FlatDbslRuntime *rt, uint32_t stmt_id, int *out_count, char *err,
                           unsigned long err_sz);
int flat_dbsl_column_name(FlatDbslRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                          FlatStringPool *pool, char *err, unsigned long err_sz);
int flat_dbsl_column_names(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                           FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
/* Performs one sqlite3_step; returns null in *out when DONE, else LIST or OBJECT. */
int flat_dbsl_row(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                 FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
int flat_dbsl_row_obj(FlatDbslRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                    FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
int flat_dbsl_affected_rows(FlatDbslRuntime *rt, uint32_t db_id, sqlite3_int64 *out_rows,
                            char *err, unsigned long err_sz);
int flat_dbsl_last_insert_rowid(FlatDbslRuntime *rt, uint32_t db_id, sqlite3_int64 *out_rowid,
                                char *err, unsigned long err_sz);
#endif
