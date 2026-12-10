#include "flat_dbsl_runtime.h"
#include <stdio.h>
#include <string.h>
void flat_dbsl_runtime_init(FlatDbslRuntime *rt) { if (rt) { memset(rt, 0, sizeof(*rt)); rt->next_id = 1; } }
void flat_dbsl_runtime_destroy(FlatDbslRuntime *rt) { int i; if (!rt) return; for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (rt->entries[i].db) { sqlite3_close_v2(rt->entries[i].db); rt->entries[i].db=NULL; rt->entries[i].id=0; } }
int flat_dbsl_open(FlatDbslRuntime *rt, const char *path, uint32_t *out_id, char *err, unsigned long err_sz) {
 int i, rc; sqlite3 *db=NULL; uint32_t id;
 if (!rt || !path || !out_id || !path[0]) return -1;
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (!rt->entries[i].db) break;
 if (i==FLAT_DBSL_MAX_CONNECTIONS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.connections.limit"); return -1; }
 rc=sqlite3_open_v2(path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,NULL);
 if (rc!=SQLITE_OK) { if(err&&err_sz) snprintf(err,err_sz,"%s",db?sqlite3_errmsg(db):sqlite3_errstr(rc)); if(db) sqlite3_close_v2(db); return -1; }
 id=rt->next_id++; if (!id) id=rt->next_id++;
 rt->entries[i].id=id; rt->entries[i].db=db; *out_id=id; return 0;
}
int flat_dbsl_close(FlatDbslRuntime *rt, uint32_t id, char *err, unsigned long err_sz) {
 int i,rc; if(!rt||!id) return -1;
 for(i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if(rt->entries[i].id==id && rt->entries[i].db) break;
 if(i==FLAT_DBSL_MAX_CONNECTIONS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.invalid-handle"); return -1; }
 rc=sqlite3_close(rt->entries[i].db); if(rc!=SQLITE_OK) { if(err&&err_sz) snprintf(err,err_sz,"%s",sqlite3_errstr(rc)); return -1; }
 rt->entries[i].db=NULL; rt->entries[i].id=0; return 0;
}
