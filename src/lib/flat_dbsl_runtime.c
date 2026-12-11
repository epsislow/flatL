#include "flat_dbsl_runtime.h"
#include <limits.h>
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

static char flat_dbsl_path_prefix[1024];
int flat_dbsl_set_path_prefix(const char *prefix) {
 size_t n = prefix ? strlen(prefix) : 0;
 if (n >= sizeof(flat_dbsl_path_prefix)) return -1;
 if (n && prefix[n - 1] != '/') return -1;
 if (n) memcpy(flat_dbsl_path_prefix, prefix, n);
 flat_dbsl_path_prefix[n] = 0;
 return 0;
}
#if defined(__EMSCRIPTEN__)
static int flat_dbsl_resolve_path(const char *path, char *out, size_t out_sz) {
 size_t prefix_len, path_len, i;
 if (!path || !out || !out_sz) return -1;
 prefix_len = strlen(flat_dbsl_path_prefix);
 if (!prefix_len || path[0] == '/' || path[0] == ':') {
  path_len = strlen(path); if (path_len >= out_sz) return -1;
  memcpy(out, path, path_len + 1); return 0;
 }
 path_len = strlen(path);
 if (prefix_len + path_len >= out_sz) return -1;
 /* Project DB paths must remain beneath the private workspace. */
 for (i = 0; i < path_len; i++) {
  if ((i == 0 || path[i - 1] == '/') && path[i] == '.' && path[i + 1] == '.' &&
      (path[i + 2] == '/' || path[i + 2] == 0)) return -1;
 }
 memcpy(out, flat_dbsl_path_prefix, prefix_len);
 memcpy(out + prefix_len, path, path_len + 1);
 return 0;
}
#endif
void flat_dbsl_runtime_init(FlatDbslRuntime *rt) { if (rt) { memset(rt, 0, sizeof(*rt)); rt->next_id = 1; } }
void flat_dbsl_runtime_destroy(FlatDbslRuntime *rt) {
 int i; if (!rt) return;
 for (i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if (rt->statements[i].stmt) {
  sqlite3_finalize(rt->statements[i].stmt); rt->statements[i].stmt=NULL;
  rt->statements[i].id=0; rt->statements[i].db_id=0;
 }
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (rt->entries[i].db) {
  sqlite3_close_v2(rt->entries[i].db); rt->entries[i].db=NULL; rt->entries[i].id=0;
 }
}
int flat_dbsl_open(FlatDbslRuntime *rt, const char *path, uint32_t *out_id, char *err, unsigned long err_sz) {
 int i, rc; sqlite3 *db=NULL; uint32_t id;
 if (!rt || !path || !out_id || !path[0]) return -1;
#if defined(__EMSCRIPTEN__)
 char resolved_path[4096];
 const char *open_path = path;
 if (flat_dbsl_resolve_path(path, resolved_path, sizeof(resolved_path)) != 0) {
  if (err && err_sz) snprintf(err, err_sz, "dbsl.path.invalid");
  return -1;
 }
 open_path = resolved_path;
#else
 const char *open_path = path;
#endif
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++) if (!rt->entries[i].db) break;
 if (i==FLAT_DBSL_MAX_CONNECTIONS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.connections.limit"); return -1; }
 #if defined(__EMSCRIPTEN__)
 rc=sqlite3_open_v2(open_path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,NULL);
#else
 rc=sqlite3_open_v2(open_path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,NULL);
#endif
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

static FlatDbslEntry *flat_dbsl_find_db(FlatDbslRuntime *rt, uint32_t id) {
 int i; if (!rt || !id) return NULL;
 for (i=0;i<FLAT_DBSL_MAX_CONNECTIONS;i++)
  if (rt->entries[i].id==id && rt->entries[i].db) return &rt->entries[i];
 return NULL;
}
int flat_dbsl_exec(FlatDbslRuntime *rt, uint32_t id, const char *sql, char *err, unsigned long err_sz) {
 FlatDbslEntry *entry=flat_dbsl_find_db(rt,id); char *msg=NULL; int rc;
 if (!entry || !sql || !sql[0]) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.exec.args"); return -1; }
 rc=sqlite3_exec(entry->db,sql,NULL,NULL,&msg);
 if (rc!=SQLITE_OK) { if(err&&err_sz) snprintf(err,err_sz,"%s",msg?msg:sqlite3_errmsg(entry->db)); sqlite3_free(msg); return -1; }
 sqlite3_free(msg); return 0;
}
int flat_dbsl_prepare(FlatDbslRuntime *rt, uint32_t db_id, const char *sql,
                      uint32_t *out_id, char *err, unsigned long err_sz) {
 FlatDbslEntry *entry=flat_dbsl_find_db(rt,db_id); sqlite3_stmt *stmt=NULL; const char *tail=NULL;
 uint32_t id; int i,rc;
 if (!entry || !sql || !sql[0] || !out_id) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.prepare.args"); return -1; }
 for(i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if(!rt->statements[i].stmt) break;
 if(i==FLAT_DBSL_MAX_STATEMENTS) { if(err&&err_sz) snprintf(err,err_sz,"dbsl.statements.limit"); return -1; }
 rc=sqlite3_prepare_v2(entry->db,sql,-1,&stmt,&tail);
 if(rc!=SQLITE_OK || !stmt) { if(err&&err_sz) snprintf(err,err_sz,"%s",sqlite3_errmsg(entry->db)); if(stmt) sqlite3_finalize(stmt); return -1; }
 while(tail && (*tail==' '||*tail=='\t'||*tail=='\r'||*tail=='\n'||*tail==';')) tail++;
 if(tail && *tail) { sqlite3_finalize(stmt); if(err&&err_sz) snprintf(err,err_sz,"dbsl.prepare.multiple-statements"); return -1; }
 id=rt->next_statement_id++; if(!id) id=rt->next_statement_id++;
 rt->statements[i].id=id; rt->statements[i].db_id=db_id; rt->statements[i].stmt=stmt; *out_id=id; return 0;
}

static FlatDbslStatementEntry *flat_dbsl_find_stmt(FlatDbslRuntime *rt, uint32_t id) {
 int i; if(!rt||!id)return NULL;
 for(i=0;i<FLAT_DBSL_MAX_STATEMENTS;i++) if(rt->statements[i].id==id&&rt->statements[i].stmt)return &rt->statements[i];
 return NULL;
}
int flat_dbsl_bind(FlatDbslRuntime *rt,uint32_t stmt_id,int index,const FlatValue *value,const FlatStringPool *pool,char *err,unsigned long err_sz) {
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id); int rc=SQLITE_MISMATCH;
 if(!e||!value||index<1||index>sqlite3_bind_parameter_count(e->stmt)){if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.args");return -1;}
 switch(value->tag){
  case VAL_NULL: rc=sqlite3_bind_null(e->stmt,index);break;
  case VAL_BOOL: rc=sqlite3_bind_int(e->stmt,index,value->u.boolean?1:0);break;
  case VAL_NUMBER: {
   FlatNumStor st=flat_number_stor(value);
   if(st>=FLAT_NUM_STOR_U8&&st<=FLAT_NUM_STOR_U64) rc=sqlite3_bind_int64(e->stmt,index,(sqlite3_int64)value->u.number.payload.u64);
   else if(st>=FLAT_NUM_STOR_S8&&st<=FLAT_NUM_STOR_S64) rc=sqlite3_bind_int64(e->stmt,index,(sqlite3_int64)value->u.number.payload.i64);
   else rc=sqlite3_bind_double(e->stmt,index,flat_number_as_f64(value));
   break;
  }
  case VAL_STR_INLINE: rc=sqlite3_bind_text(e->stmt,index,value->u.ins.bytes,(int)value->u.ins.len,SQLITE_TRANSIENT);break;
  case VAL_STR_REF: {size_t n=0;const uint8_t *p=flat_pool_read(pool,value->u.ref_id,&n);if(!p||n>(size_t)INT_MAX){if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.string");return -1;}rc=sqlite3_bind_text(e->stmt,index,(const char*)p,(int)n,SQLITE_TRANSIENT);break;}
  default: if(err&&err_sz)snprintf(err,err_sz,"dbsl.bind.type");return -1;
 }
 if(rc!=SQLITE_OK){if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errstr(rc));return -1;}return 0;
}
int flat_dbsl_step(FlatDbslRuntime *rt,uint32_t stmt_id,int *has_row,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);int rc;if(!e||!has_row){if(err&&err_sz)snprintf(err,err_sz,"dbsl.step.handle");return -1;}
 rc=sqlite3_step(e->stmt);if(rc==SQLITE_ROW){*has_row=1;return 0;}if(rc==SQLITE_DONE){*has_row=0;return 0;}if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errmsg(sqlite3_db_handle(e->stmt)));return -1;
}
int flat_dbsl_column(FlatDbslRuntime *rt,uint32_t stmt_id,int index,FlatValue *out,FlatStringPool *pool,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);int type;const void *data;int n;uint32_t ref;
 if(!e||!out||index<0||index>=sqlite3_column_count(e->stmt)){if(err&&err_sz)snprintf(err,err_sz,"dbsl.column.index");return -1;}
 type=sqlite3_column_type(e->stmt,index);
 switch(type){
  case SQLITE_NULL:return flat_value_set_null(out);
  case SQLITE_INTEGER:return flat_number_set_for_slot_kind(out,FLAT_SLOT_TYPE_S64,0,(int64_t)sqlite3_column_int64(e->stmt,index),0.0);
  case SQLITE_FLOAT:return flat_value_set_number(out,sqlite3_column_double(e->stmt,index));
  case SQLITE_TEXT: data=sqlite3_column_text(e->stmt,index);n=sqlite3_column_bytes(e->stmt,index);break;
  case SQLITE_BLOB: data=sqlite3_column_blob(e->stmt,index);n=sqlite3_column_bytes(e->stmt,index);break;
  default: if(err&&err_sz)snprintf(err,err_sz,"dbsl.column.type");return -1;
 }
 if(n<0||(!data&&n)){if(err&&err_sz)snprintf(err,err_sz,"dbsl.column.data");return -1;}
 if((size_t)n<=FLAT_INLINE_STR_MAX)return flat_value_set_str_inline(out,data?(const char*)data:"",(size_t)n);
 if(flat_pool_alloc_copy(pool,data,(size_t)n,&ref)!=0){if(err&&err_sz)snprintf(err,err_sz,"dbsl.column.pool");return -1;}
 if(flat_value_set_str_ref(out,ref)!=0){flat_pool_release(pool,ref);return -1;}return 0;
}
int flat_dbsl_finalize(FlatDbslRuntime *rt,uint32_t stmt_id,char *err,unsigned long err_sz){
 FlatDbslStatementEntry *e=flat_dbsl_find_stmt(rt,stmt_id);int rc;if(!e){if(err&&err_sz)snprintf(err,err_sz,"dbsl.invalid-statement");return -1;}
 rc=sqlite3_finalize(e->stmt);e->stmt=NULL;e->id=0;e->db_id=0;if(rc!=SQLITE_OK){if(err&&err_sz)snprintf(err,err_sz,"%s",sqlite3_errstr(rc));return -1;}return 0;
}
