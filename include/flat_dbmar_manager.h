#ifndef FLAT_DBMAR_MANAGER_H
#define FLAT_DBMAR_MANAGER_H

#include <pthread.h>
#include <stdint.h>
#include "flat_dbmar_runtime.h"

#define FLAT_DBMAR_MANAGER_ID_SLOT_BITS 8u
#define FLAT_DBMAR_MANAGER_ID_SLOT_MASK UINT64_C(0xff)
#define FLAT_DBMAR_MANAGER_TOKEN_BITS 24u
#define FLAT_DBMAR_MANAGER_GENERATION_BITS 32u
#define FLAT_DBMAR_MANAGER_GENERATION_MAX UINT32_MAX

typedef struct FlatDbmarManagerSlot {
    uint64_t generation;
    uint32_t runtime_id;
    int active;
    int retired;
} FlatDbmarManagerSlot;

typedef struct FlatDbmarManagerStatementSlot {
    uint64_t generation;
    uint32_t runtime_id;
    uint64_t connection_id;
    int active;
    int retired;
} FlatDbmarManagerStatementSlot;

typedef struct FlatDbmarManager {
    pthread_mutex_t mutex;
    FlatDbmarRuntime runtime;
    FlatDbmarManagerSlot slots[FLAT_DBMAR_MAX_CONNECTIONS];
    FlatDbmarManagerStatementSlot statement_slots[FLAT_DBMAR_MAX_STATEMENTS];
    uint32_t manager_token;
    int initialized;
} FlatDbmarManager;

/*
 * The manager is the synchronization boundary for remote/server callers.
 * Do not access manager.runtime directly while the manager is in use.
 * This first increment exposes open/close/exec; statement operations are
 * added in a later increment and must use the same manager mutex.
 */
int flat_dbmar_manager_init(FlatDbmarManager *manager);
void flat_dbmar_manager_destroy(FlatDbmarManager *manager);
int flat_dbmar_manager_open(FlatDbmarManager *manager, const char *dsn,
                            uint64_t *out_id, char *err, unsigned long err_sz);
int flat_dbmar_manager_close(FlatDbmarManager *manager, uint64_t id,
                             char *err, unsigned long err_sz);
int flat_dbmar_manager_close_all(FlatDbmarManager *manager, unsigned int *out_closed,
                                 char *err, unsigned long err_sz);
int flat_dbmar_manager_exec(FlatDbmarManager *manager, uint64_t id, const char *sql,
                            char *err, unsigned long err_sz);
int flat_dbmar_manager_query_json(FlatDbmarManager *manager, uint64_t id, const char *sql,
                                  unsigned int max_rows, char *out, size_t out_sz,
                                  char *err, unsigned long err_sz);
int flat_dbmar_manager_prepare(FlatDbmarManager *manager, uint64_t connection_id,
                               const char *sql, uint64_t *out_statement_id,
                               char *err, unsigned long err_sz);
int flat_dbmar_manager_bind(FlatDbmarManager *manager, uint64_t statement_id, int index,
                            const FlatValue *value, const FlatStringPool *pool,
                            char *err, unsigned long err_sz);
int flat_dbmar_manager_step(FlatDbmarManager *manager, uint64_t statement_id, int *has_row,
                            char *err, unsigned long err_sz);
int flat_dbmar_manager_column(FlatDbmarManager *manager, uint64_t statement_id, int index,
                              FlatValue *out, FlatStringPool *pool,
                              char *err, unsigned long err_sz);
int flat_dbmar_manager_finalize(FlatDbmarManager *manager, uint64_t statement_id,
                                char *err, unsigned long err_sz);
int flat_dbmar_manager_column_count(FlatDbmarManager *manager, uint64_t statement_id,
                                    int *out_count, char *err, unsigned long err_sz);
int flat_dbmar_manager_column_name(FlatDbmarManager *manager, uint64_t statement_id, int index,
                                   FlatValue *out, FlatStringPool *pool,
                                   char *err, unsigned long err_sz);
int flat_dbmar_manager_column_names(FlatDbmarManager *manager, uint64_t statement_id,
                                    FlatCollectionPool *coll, FlatStringPool *pool,
                                    FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_manager_row(FlatDbmarManager *manager, uint64_t statement_id,
                           FlatCollectionPool *coll, FlatStringPool *pool,
                           FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_manager_row_obj(FlatDbmarManager *manager, uint64_t statement_id,
                               FlatCollectionPool *coll, FlatStringPool *pool,
                               FlatValue *out, char *err, unsigned long err_sz);
int flat_dbmar_manager_affected_rows(FlatDbmarManager *manager, uint64_t connection_id,
                                     unsigned long long *out_rows,
                                     char *err, unsigned long err_sz);
int flat_dbmar_manager_last_insert_id(FlatDbmarManager *manager, uint64_t connection_id,
                                      unsigned long long *out_id,
                                      char *err, unsigned long err_sz);

#endif
