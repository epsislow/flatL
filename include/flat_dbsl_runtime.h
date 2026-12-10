#ifndef FLAT_DBSL_RUNTIME_H
#define FLAT_DBSL_RUNTIME_H
#include <stdint.h>
#include <sqlite3.h>
#define FLAT_DBSL_MAX_CONNECTIONS 64
typedef struct FlatDbslEntry { uint32_t id; sqlite3 *db; } FlatDbslEntry;
typedef struct FlatDbslRuntime { FlatDbslEntry entries[FLAT_DBSL_MAX_CONNECTIONS]; uint32_t next_id; } FlatDbslRuntime;
void flat_dbsl_runtime_init(FlatDbslRuntime *rt);
void flat_dbsl_runtime_destroy(FlatDbslRuntime *rt);
int flat_dbsl_open(FlatDbslRuntime *rt, const char *path, uint32_t *out_id, char *err, unsigned long err_sz);
int flat_dbsl_close(FlatDbslRuntime *rt, uint32_t id, char *err, unsigned long err_sz);
#endif
