#ifndef FLAT_DBLM_RUNTIME_H
#define FLAT_DBLM_RUNTIME_H

#include <stddef.h>
#include <stdint.h>
#include "flat_value.h"

#define FLAT_DBLM_MAX_HANDLES 32
#define FLAT_DBLM_PATH_MAX 1024

typedef struct FlatDblmEntry {
    uint32_t id;
    int global_index;
} FlatDblmEntry;

typedef struct FlatDblmRuntime {
    FlatDblmEntry entries[FLAT_DBLM_MAX_HANDLES];
    uint32_t next_id;
} FlatDblmRuntime;

void flat_dblm_runtime_init(FlatDblmRuntime *rt);
void flat_dblm_runtime_destroy(FlatDblmRuntime *rt);
int flat_dblm_open(FlatDblmRuntime *rt, const char *path, uint32_t *out_id,
                   char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_close(FlatDblmRuntime *rt, uint32_t id, char *err, size_t err_sz,
                    int *out_lmdb_code);
int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_get(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, FlatValue *out, FlatStringPool *pool,
                  int *out_found, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_del(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, int *out_deleted,
                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_has(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, int *out_found,
                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_sync(FlatDblmRuntime *rt, uint32_t id,
                   char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_count(FlatDblmRuntime *rt, uint32_t id, uint64_t *out_count,
                    char *err, size_t err_sz, int *out_lmdb_code);

#endif
