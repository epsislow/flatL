#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_dbsl_runtime.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
static int dbsl_fail(FlatNativeCtx *ctx, const char *reason) {
    char detail[64];
    if (ctx && ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    if (ctx && reason) {
        snprintf(detail, sizeof detail, "%s", reason);
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", detail);
    }
    return -1;
}
static sqlite3 *dbsl_db_for_connection(FlatNativeCtx *ctx, uint32_t id) {
 int i;
 if (!ctx || !ctx->dbsl) return NULL;
 for (i = 0; i < FLAT_DBSL_MAX_CONNECTIONS; ++i)
  if (ctx->dbsl->entries[i].id == id && ctx->dbsl->entries[i].db) return ctx->dbsl->entries[i].db;
 return NULL;
}
static sqlite3 *dbsl_db_for_statement(FlatNativeCtx *ctx, uint32_t id) {
 int i;
 if (!ctx || !ctx->dbsl) return NULL;
 for (i = 0; i < FLAT_DBSL_MAX_STATEMENTS; ++i) {
  FlatDbslStatementEntry *entry = &ctx->dbsl->statements[i];
  int j;
  if (entry->id != id || !entry->stmt) continue;
  for (j = 0; j < FLAT_DBSL_MAX_CONNECTIONS; ++j)
   if (ctx->dbsl->entries[j].id == entry->db_id && ctx->dbsl->entries[j].db)
    return ctx->dbsl->entries[j].db;
  return sqlite3_db_handle(entry->stmt);
 }
 return NULL;
}
/* Only publish errors that SQLite itself reports. FlatL argument/handle errors
   remain ordinary native failures and must not masquerade as SQLite errors. */
static void dbsl_capture_sqlite_error(FlatNativeCtx *ctx, sqlite3 *db, const char *fallback) {
 int primary, extended;
 const char *message;
 if (!ctx || !ctx->external_error || !db) return;
 if (fallback && strncmp(fallback, "dbsl.", 5) == 0) return;
 primary = sqlite3_errcode(db);
 extended = sqlite3_extended_errcode(db);
 if (primary == SQLITE_OK && extended == SQLITE_OK) return;
 message = sqlite3_errmsg(db);
 if (!message || !message[0] || strcmp(message, "not an error") == 0) message = fallback;
 (void)flat_external_error_set(ctx->external_error, "sqlite3",
                               message && message[0] ? message : "SQLite operation failed",
                               1, primary, 1, extended);
}
static int dbsl_handle(FlatNativeCtx *ctx,const char *expr,uint32_t *id) { FlatValue v; double n; if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1; n=flat_number_as_f64(&v); if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1; *id=(uint32_t)n; return 0; }
static void dbsl_capture_runtime_error(FlatNativeCtx *ctx) {
 FlatDbslRuntime *rt;
 if (!ctx || !ctx->external_error || !(rt = ctx->dbsl) || !rt->last_error_valid) return;
 (void)flat_external_error_set(ctx->external_error, "sqlite3",
                               rt->last_error_message[0] ? rt->last_error_message : "SQLite operation failed",
                               1, rt->last_error_code, 1, rt->last_error_extended_code);
}
int flat_native_dbsl_open(FlatNativeCtx *ctx) {
 char arg[FGIR_MAX_LINE],path[4096]; FlatValue v; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); { char *p=flat_native_trim(arg); if(!*p||strchr(p,','))return dbsl_fail(ctx,"dbsl.open.args"); if(flat_native_parse_expr(ctx,p,&v)!=0||flat_value_get_cstr(&v,ctx->pool,path,sizeof(path))!=0)return dbsl_fail(ctx,"dbsl.open.path"); }
 if(flat_dbsl_open(ctx->dbsl,path,&id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0){dbsl_capture_runtime_error(ctx);return dbsl_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbsl.open.failed");}
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_number(ctx->out,(double)id);
}
int flat_native_dbsl_close(FlatNativeCtx *ctx) {
 char arg[128]; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); if(dbsl_handle(ctx,flat_native_trim(arg),&id)!=0)return dbsl_fail(ctx,"dbsl.close.args");
 if(flat_dbsl_close(ctx->dbsl,id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0){dbsl_capture_runtime_error(ctx);return dbsl_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbsl.close.failed");}
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_bool(ctx->out,1);
}

static int dbsl_split_two(const char *src, char *a, size_t asz, char *b, size_t bsz) {
 int depth=0, quote=0, esc=0; const char *p, *comma=NULL; size_t na,nb;
 if(!src) return -1;
 for(p=src;*p;p++) {
  if(quote) { if(esc) esc=0; else if(*p=='\\') esc=1; else if(*p==quote) quote=0; continue; }
  if(*p=='\''||*p=='"') { quote=*p; continue; }
  if(*p=='('||*p=='['||*p=='{') depth++;
  else if(*p==')'||*p==']'||*p=='}') depth--;
  else if(*p==','&&depth==0) { if(comma) return -1; comma=p; }
 }
 if(!comma||quote||depth!=0) return -1;
 na=(size_t)(comma-src); while(na&& (src[na-1]==' '||src[na-1]=='\t')) na--;
 while(na&&(*src==' '||*src=='\t')) { src++; na--; }
 p=comma+1; while(*p==' '||*p=='\t')p++; nb=strlen(p); while(nb&&(p[nb-1]==' '||p[nb-1]=='\t'))nb--;
 if(!na||!nb||na>=asz||nb>=bsz)return -1;
 memcpy(a,src,na);a[na]=0;memcpy(b,p,nb);b[nb]=0;return 0;
}
static int dbsl_parse_two(FlatNativeCtx *ctx, uint32_t *db_id, char *sql, size_t sql_sz) {
 char a[128],b[8192]; FlatValue v; double n;
 if(dbsl_split_two(ctx->inner,a,sizeof(a),b,sizeof(b))!=0)return -1;
 if(flat_native_parse_expr(ctx,a,&v)!=0||v.tag!=VAL_NUMBER)return -1;
 n=flat_number_as_f64(&v);if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1;
 *db_id=(uint32_t)n;
 if(flat_native_parse_expr(ctx,b,&v)!=0||flat_value_get_cstr(&v,ctx->pool,sql,sql_sz)!=0)return -1;
 return 0;
}
int flat_native_dbsl_exec(FlatNativeCtx *ctx) {
 uint32_t db_id; char sql[8192], error[1024];
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 if(dbsl_parse_two(ctx,&db_id,sql,sizeof(sql))!=0)return dbsl_fail(ctx,"dbsl.exec.args");
 error[0] = 0;
 if(flat_dbsl_exec(ctx->dbsl,db_id,sql,error,sizeof(error))!=0) {
   dbsl_capture_sqlite_error(ctx, dbsl_db_for_connection(ctx, db_id), error);
   return dbsl_fail(ctx,"dbsl.exec");
 }
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_bool(ctx->out,1);
}
int flat_native_dbsl_prepare(FlatNativeCtx *ctx) {
 uint32_t db_id,stmt_id; char sql[8192];
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 if(dbsl_parse_two(ctx,&db_id,sql,sizeof(sql))!=0)return dbsl_fail(ctx,"dbsl.prepare.args");
 if(flat_dbsl_prepare(ctx->dbsl,db_id,sql,&stmt_id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0) {
  dbsl_capture_sqlite_error(ctx, dbsl_db_for_connection(ctx, db_id), ctx->panic_detail);
  return dbsl_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbsl.prepare.failed");
 }
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_number(ctx->out,(double)stmt_id);
}

static int dbsl_split_three(char *src,char **a,char **b,char **c){
 int depth=0,quote=0,esc=0,n=0;char *p,*start=src;
 for(p=src;;p++){char ch=*p;if(quote){if(esc)esc=0;else if(ch=='\\')esc=1;else if(ch==quote)quote=0;}else if(ch=='\''||ch=='"')quote=ch;else if(ch=='('||ch=='['||ch=='{')depth++;else if(ch==')'||ch==']'||ch=='}')depth--;else if((ch==','&&depth==0)||ch==0){if(n>=3||depth<0||quote)return -1;if(ch)*p=0; if(n==0)*a=flat_native_trim(start);else if(n==1)*b=flat_native_trim(start);else *c=flat_native_trim(start);n++;if(!ch)break;start=p+1;}}
 return n==3?0:-1;
}
static int dbsl_parse_uint(FlatNativeCtx *ctx,const char *expr,uint32_t *out){FlatValue v;double n;if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1;n=flat_number_as_f64(&v);if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1;*out=(uint32_t)n;return 0;}
static int dbsl_parse_index(FlatNativeCtx *ctx,const char *expr,int min,int *out){FlatValue v;double n;if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1;n=flat_number_as_f64(&v);if(n<min||n>2147483647.0||n!=(double)(int)n)return -1;*out=(int)n;return 0;}
int flat_native_dbsl_bind(FlatNativeCtx *ctx) {
    char buf[8192], *a, *b, *c;
    uint32_t stmt;
    int index;
    FlatValue value;
    int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbsl_split_three(buf, &a, &b, &c) || dbsl_parse_uint(ctx, a, &stmt) ||
        dbsl_parse_index(ctx, b, 1, &index) ||
        flat_native_parse_expr(ctx, c, &value) != 0)
        return dbsl_fail(ctx, "dbsl.bind.args");
    rc = flat_dbsl_bind(ctx->dbsl, stmt, index, &value, ctx->pool,
                        ctx->panic_detail, sizeof ctx->panic_detail);
    flat_native_parse_rhs_release(ctx, &value);
    if (rc) {
        dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt),
                                  ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbsl.bind.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dbsl_parse_stmt_list(FlatNativeCtx *ctx, uint32_t *stmt, FlatValue *list_out) {
    char a[128];
    char b[FGIR_MAX_LINE];

    if (dbsl_split_two(ctx->inner, a, sizeof a, b, sizeof b) != 0) {
        return -1;
    }
    if (dbsl_parse_uint(ctx, a, stmt) != 0) {
        return -1;
    }
    if (flat_native_parse_expr(ctx, b, list_out) != 0) {
        return -1;
    }
    return 0;
}

int flat_native_dbsl_binds(FlatNativeCtx *ctx) {
    uint32_t stmt;
    FlatValue list_v;
    int len;
    int i;
    int rc;

    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl || !ctx->coll) {
        return dbsl_fail(ctx, "dbsl.context");
    }
    if (dbsl_parse_stmt_list(ctx, &stmt, &list_v) != 0) {
        return dbsl_fail(ctx, "dbsl.binds.args");
    }
    if (list_v.tag != VAL_LIST) {
        flat_native_parse_rhs_release(ctx, &list_v);
        return dbsl_fail(ctx, "dbsl.binds.type");
    }
    if (flat_list_len(ctx->coll, list_v.u.coll_id, &len) != 0) {
        flat_native_parse_rhs_release(ctx, &list_v);
        return dbsl_fail(ctx, "dbsl.binds.list");
    }
    for (i = 0; i < len; i++) {
        FlatValue elem;

        if (flat_list_get(ctx->coll, list_v.u.coll_id, i, &elem) != 0) {
            flat_native_parse_rhs_release(ctx, &list_v);
            return dbsl_fail(ctx, "dbsl.binds.list");
        }
        rc = flat_dbsl_bind(ctx->dbsl, stmt, i + 1, &elem, ctx->pool, ctx->panic_detail,
                            sizeof ctx->panic_detail);
        if (rc) {
            flat_native_parse_rhs_release(ctx, &list_v);
            dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt), ctx->panic_detail);
            return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbsl.binds.failed");
        }
    }
    flat_native_parse_rhs_release(ctx, &list_v);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dbsl_step(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    int row;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.step.args");
    if (flat_dbsl_step(ctx->dbsl, stmt, &row, ctx->panic_detail,
                       sizeof ctx->panic_detail)) {
        dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt),
                                  ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbsl.step.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, row);
}
int flat_native_dbsl_column(FlatNativeCtx *ctx) {
    char buf[256], a[128], b[128];
    uint32_t stmt;
    int index;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbsl_split_two(buf, a, sizeof a, b, sizeof b) != 0)
        return dbsl_fail(ctx, "dbsl.column.args");
    if (dbsl_parse_uint(ctx, a, &stmt) || dbsl_parse_index(ctx, b, 0, &index))
        return dbsl_fail(ctx, "dbsl.column.args");
    if (flat_dbsl_column(ctx->dbsl, stmt, index, ctx->out, ctx->pool,
                         ctx->panic_detail, sizeof ctx->panic_detail)) {
        dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt),
                                  ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbsl.column.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}
int flat_native_dbsl_finalize(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    sqlite3 *db;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.finalize.args");
    db = dbsl_db_for_statement(ctx, stmt);
    if (flat_dbsl_finalize(ctx->dbsl, stmt, ctx->panic_detail,
                           sizeof ctx->panic_detail)) {
        dbsl_capture_sqlite_error(ctx, db, ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbsl.finalize.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dbsl_column_count(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    int count;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.columnCount.args");
    if (flat_dbsl_column_count(ctx->dbsl, stmt, &count, ctx->panic_detail,
                               sizeof ctx->panic_detail))
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                    : "dbsl.columnCount.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)count);
}

int flat_native_dbsl_column_name(FlatNativeCtx *ctx) {
    char buf[256], a[128], b[128];
    uint32_t stmt;
    int index;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl || !ctx->pool)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbsl_split_two(buf, a, sizeof a, b, sizeof b) != 0)
        return dbsl_fail(ctx, "dbsl.columnName.args");
    if (dbsl_parse_uint(ctx, a, &stmt) || dbsl_parse_index(ctx, b, 0, &index))
        return dbsl_fail(ctx, "dbsl.columnName.args");
    if (flat_dbsl_column_name(ctx->dbsl, stmt, index, ctx->out, ctx->pool,
                              ctx->panic_detail, sizeof ctx->panic_detail))
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbsl.columnName.failed");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbsl_column_names(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl || !ctx->coll ||
        !ctx->pool)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.columnNames.args");
    if (flat_dbsl_column_names(ctx->dbsl, stmt, ctx->coll, ctx->pool, ctx->out,
                               ctx->panic_detail, sizeof ctx->panic_detail))
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbsl.columnNames.failed");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbsl_row(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl || !ctx->coll ||
        !ctx->pool)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.row.args");
    if (flat_dbsl_row(ctx->dbsl, stmt, ctx->coll, ctx->pool, ctx->out, ctx->panic_detail,
                      sizeof ctx->panic_detail)) {
        dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt), ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbsl.row.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbsl_row_obj(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl || !ctx->coll ||
        !ctx->pool)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbsl_fail(ctx, "dbsl.rowObj.args");
    if (flat_dbsl_row_obj(ctx->dbsl, stmt, ctx->coll, ctx->pool, ctx->out, ctx->panic_detail,
                          sizeof ctx->panic_detail)) {
        dbsl_capture_sqlite_error(ctx, dbsl_db_for_statement(ctx, stmt), ctx->panic_detail);
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbsl.rowObj.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbsl_affected_rows(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t db_id;
    sqlite3_int64 rows;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &db_id))
        return dbsl_fail(ctx, "dbsl.affectedRows.args");
    if (flat_dbsl_affected_rows(ctx->dbsl, db_id, &rows, ctx->panic_detail,
                                sizeof ctx->panic_detail))
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbsl.affectedRows.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_number_set_for_slot_kind(ctx->out, FLAT_SLOT_TYPE_S64, 0, (int64_t)rows, 0.0);
}

int flat_native_dbsl_last_insert_id(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t db_id;
    sqlite3_int64 rowid;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbsl)
        return dbsl_fail(ctx, "dbsl.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbsl_parse_uint(ctx, flat_native_trim(arg), &db_id))
        return dbsl_fail(ctx, "dbsl.lastInsertId.args");
    if (flat_dbsl_last_insert_rowid(ctx->dbsl, db_id, &rowid, ctx->panic_detail,
                                    sizeof ctx->panic_detail))
        return dbsl_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbsl.lastInsertId.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_number_set_for_slot_kind(ctx->out, FLAT_SLOT_TYPE_S64, 0, (int64_t)rowid, 0.0);
}
