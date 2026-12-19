#ifndef FLAT_DBMAR_BACKEND_H
#define FLAT_DBMAR_BACKEND_H

#include <stdint.h>
#include "flat_value.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Backend-neutral DBMAR contract used by FlatL native wrappers. A backend
 * instance is owned by one VM. Handles are local uint32_t values. */
typedef struct FlatDbmarBackendOps {
    void (*destroy)(void *state);
    int (*open)(void *state, const char *dsn, uint32_t *id, char *err, unsigned long err_sz);
    int (*close)(void *state, uint32_t id, char *err, unsigned long err_sz);
    int (*exec)(void *state, uint32_t id, const char *sql, char *err, unsigned long err_sz);
    int (*prepare)(void *state, uint32_t db_id, const char *sql, uint32_t *stmt_id, char *err, unsigned long err_sz);
    int (*bind)(void *state, uint32_t stmt_id, int index, const FlatValue *value,
                const FlatStringPool *pool, char *err, unsigned long err_sz);
    int (*step)(void *state, uint32_t stmt_id, int *has_row, char *err, unsigned long err_sz);
    int (*column)(void *state, uint32_t stmt_id, int index, FlatValue *out,
                  FlatStringPool *pool, char *err, unsigned long err_sz);
    int (*finalize)(void *state, uint32_t stmt_id, char *err, unsigned long err_sz);
    int (*column_count)(void *state, uint32_t stmt_id, int *count, char *err, unsigned long err_sz);
    int (*column_name)(void *state, uint32_t stmt_id, int index, FlatValue *out,
                       FlatStringPool *pool, char *err, unsigned long err_sz);
    int (*column_names)(void *state, uint32_t stmt_id, FlatCollectionPool *coll,
                        FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
    int (*row)(void *state, uint32_t stmt_id, FlatCollectionPool *coll,
               FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
    int (*row_obj)(void *state, uint32_t stmt_id, FlatCollectionPool *coll,
                   FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz);
    int (*affected_rows)(void *state, uint32_t id, unsigned long long *rows, char *err, unsigned long err_sz);
    int (*last_insert_id)(void *state, uint32_t id, unsigned long long *value, char *err, unsigned long err_sz);
} FlatDbmarBackendOps;

typedef struct FlatDbmarBackend {
    const FlatDbmarBackendOps *ops;
    void *state;
} FlatDbmarBackend;

int flat_dbmar_backend_valid(const FlatDbmarBackend *backend);

#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
struct FlatDbmarRuntime;
void flat_dbmar_backend_native_init(FlatDbmarBackend *backend, struct FlatDbmarRuntime *runtime);
#endif
#if defined(FLAT_WITH_DBMAR_WASM) && FLAT_WITH_DBMAR_WASM
int flat_dbmar_backend_wasm_init(FlatDbmarBackend *backend, const char *bridge_url, const char *token, char *err, unsigned long err_sz);
#endif

#ifdef __cplusplus
}
#endif
#endif
