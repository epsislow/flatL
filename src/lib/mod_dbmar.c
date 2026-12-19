#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_dbmar_runtime.h"
#include "flat_dbmar_backend.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
static int dbmar_fail(FlatNativeCtx *ctx,const char *reason) { if(ctx&&ctx->io_status)*ctx->io_status=FLAT_IO_ERR; if(ctx&&reason)snprintf(ctx->panic_detail,sizeof(ctx->panic_detail),"%s",reason); return -1; }
static int dbmar_handle(FlatNativeCtx *ctx,const char *expr,uint32_t *id) { FlatValue v; double n; if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1; n=flat_number_as_f64(&v); if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1; *id=(uint32_t)n; return 0; }
static void dbmar_capture_runtime_error(FlatNativeCtx *ctx) {
 FlatDbmarRuntime *rt;
 if (!ctx || !ctx->external_error || !(rt = ctx->dbmar) || !rt->last_error_valid) return;
 (void)flat_external_error_set(ctx->external_error, "mariadb",
                               rt->last_error_message[0] ? rt->last_error_message : "MariaDB operation failed",
                               1, (int64_t)rt->last_error_code, 0, 0);
}
int flat_native_dbmar_open(FlatNativeCtx *ctx) {
 char arg[FGIR_MAX_LINE],path[4096]; FlatValue v; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))return dbmar_fail(ctx,"dbmar.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); { char *p=flat_native_trim(arg); if(!*p||strchr(p,','))return dbmar_fail(ctx,"dbmar.open.args"); if(flat_native_parse_expr(ctx,p,&v)!=0||flat_value_get_cstr(&v,ctx->pool,path,sizeof(path))!=0)return dbmar_fail(ctx,"dbmar.open.dsn"); }
 if(ctx->dbmar_backend->ops->open(ctx->dbmar_backend->state,path,&id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0){dbmar_capture_runtime_error(ctx);return dbmar_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbmar.open.failed");}
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_number(ctx->out,(double)id);
}
int flat_native_dbmar_close(FlatNativeCtx *ctx) {
 char arg[128]; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))return dbmar_fail(ctx,"dbmar.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); if(dbmar_handle(ctx,flat_native_trim(arg),&id)!=0)return dbmar_fail(ctx,"dbmar.close.args");
 if(ctx->dbmar_backend->ops->close(ctx->dbmar_backend->state,id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0){dbmar_capture_runtime_error(ctx);return dbmar_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbmar.close.failed");}
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_bool(ctx->out,1);
}

static int dbmar_split_two(const char *src, char *a, size_t asz, char *b, size_t bsz) {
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
static int dbmar_parse_two(FlatNativeCtx *ctx, uint32_t *db_id, char *sql, size_t sql_sz) {
 char a[128],b[8192]; FlatValue v; double n;
 if(dbmar_split_two(ctx->inner,a,sizeof(a),b,sizeof(b))!=0)return -1;
 if(flat_native_parse_expr(ctx,a,&v)!=0||v.tag!=VAL_NUMBER)return -1;
 n=flat_number_as_f64(&v);if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1;
 *db_id=(uint32_t)n;
 if(flat_native_parse_expr(ctx,b,&v)!=0||flat_value_get_cstr(&v,ctx->pool,sql,sql_sz)!=0)return -1;
 return 0;
}
int flat_native_dbmar_exec(FlatNativeCtx *ctx) {
 uint32_t db_id; char sql[8192], error[1024];
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))return dbmar_fail(ctx,"dbmar.context");
 if(dbmar_parse_two(ctx,&db_id,sql,sizeof(sql))!=0)return dbmar_fail(ctx,"dbmar.exec.args");
 error[0] = 0;
 if(ctx->dbmar_backend->ops->exec(ctx->dbmar_backend->state,db_id,sql,error,sizeof(error))!=0) {
   dbmar_capture_runtime_error(ctx);
   return dbmar_fail(ctx,"dbmar.exec");
 }
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_bool(ctx->out,1);
}
int flat_native_dbmar_prepare(FlatNativeCtx *ctx) {
 uint32_t db_id,stmt_id; char sql[8192];
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))return dbmar_fail(ctx,"dbmar.context");
 if(dbmar_parse_two(ctx,&db_id,sql,sizeof(sql))!=0)return dbmar_fail(ctx,"dbmar.prepare.args");
 if(ctx->dbmar_backend->ops->prepare(ctx->dbmar_backend->state,db_id,sql,&stmt_id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0) {
  dbmar_capture_runtime_error(ctx);
  return dbmar_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbmar.prepare.failed");
 }
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_number(ctx->out,(double)stmt_id);
}

static int dbmar_split_three(char *src,char **a,char **b,char **c){
 int depth=0,quote=0,esc=0,n=0;char *p,*start=src;
 for(p=src;;p++){char ch=*p;if(quote){if(esc)esc=0;else if(ch=='\\')esc=1;else if(ch==quote)quote=0;}else if(ch=='\''||ch=='"')quote=ch;else if(ch=='('||ch=='['||ch=='{')depth++;else if(ch==')'||ch==']'||ch=='}')depth--;else if((ch==','&&depth==0)||ch==0){if(n>=3||depth<0||quote)return -1;if(ch)*p=0; if(n==0)*a=flat_native_trim(start);else if(n==1)*b=flat_native_trim(start);else *c=flat_native_trim(start);n++;if(!ch)break;start=p+1;}}
 return n==3?0:-1;
}
static int dbmar_parse_uint(FlatNativeCtx *ctx,const char *expr,uint32_t *out){FlatValue v;double n;if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1;n=flat_number_as_f64(&v);if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1;*out=(uint32_t)n;return 0;}
static int dbmar_parse_index(FlatNativeCtx *ctx,const char *expr,int min,int *out){FlatValue v;double n;if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1;n=flat_number_as_f64(&v);if(n<min||n>2147483647.0||n!=(double)(int)n)return -1;*out=(int)n;return 0;}
int flat_native_dbmar_bind(FlatNativeCtx *ctx) {
    char buf[8192], *a, *b, *c;
    uint32_t stmt;
    int index;
    FlatValue value;
    int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbmar_split_three(buf, &a, &b, &c) || dbmar_parse_uint(ctx, a, &stmt) ||
        dbmar_parse_index(ctx, b, 1, &index) ||
        flat_native_parse_expr(ctx, c, &value) != 0)
        return dbmar_fail(ctx, "dbmar.bind.args");
    rc = ctx->dbmar_backend->ops->bind(ctx->dbmar_backend->state, stmt, index, &value, ctx->pool,
                        ctx->panic_detail, sizeof ctx->panic_detail);
    flat_native_parse_rhs_release(ctx, &value);
    if (rc) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbmar.bind.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dbmar_parse_stmt_list(FlatNativeCtx *ctx, uint32_t *stmt, FlatValue *list_out) {
    char a[128];
    char b[FGIR_MAX_LINE];

    if (dbmar_split_two(ctx->inner, a, sizeof a, b, sizeof b) != 0) {
        return -1;
    }
    if (dbmar_parse_uint(ctx, a, stmt) != 0) {
        return -1;
    }
    if (flat_native_parse_expr(ctx, b, list_out) != 0) {
        return -1;
    }
    return 0;
}

int flat_native_dbmar_binds(FlatNativeCtx *ctx) {
    uint32_t stmt;
    FlatValue list_v;
    int len;
    int i;
    int rc;

    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend) || !ctx->coll) {
        return dbmar_fail(ctx, "dbmar.context");
    }
    if (dbmar_parse_stmt_list(ctx, &stmt, &list_v) != 0) {
        return dbmar_fail(ctx, "dbmar.binds.args");
    }
    if (list_v.tag != VAL_LIST) {
        flat_native_parse_rhs_release(ctx, &list_v);
        return dbmar_fail(ctx, "dbmar.binds.type");
    }
    if (flat_list_len(ctx->coll, list_v.u.coll_id, &len) != 0) {
        flat_native_parse_rhs_release(ctx, &list_v);
        return dbmar_fail(ctx, "dbmar.binds.list");
    }
    for (i = 0; i < len; i++) {
        FlatValue elem;

        if (flat_list_get(ctx->coll, list_v.u.coll_id, i, &elem) != 0) {
            flat_native_parse_rhs_release(ctx, &list_v);
            return dbmar_fail(ctx, "dbmar.binds.list");
        }
        rc = ctx->dbmar_backend->ops->bind(ctx->dbmar_backend->state, stmt, i + 1, &elem, ctx->pool, ctx->panic_detail,
                             sizeof ctx->panic_detail);
        if (rc) {
            flat_native_parse_rhs_release(ctx, &list_v);
            dbmar_capture_runtime_error(ctx);
            return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbmar.binds.failed");
        }
    }
    flat_native_parse_rhs_release(ctx, &list_v);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dbmar_step(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    int row;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.step.args");
    if (ctx->dbmar_backend->ops->step(ctx->dbmar_backend->state, stmt, &row, ctx->panic_detail,
                       sizeof ctx->panic_detail)) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbmar.step.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, row);
}
int flat_native_dbmar_column(FlatNativeCtx *ctx) {
    char buf[256], a[128], b[128];
    uint32_t stmt;
    int index;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbmar_split_two(buf, a, sizeof a, b, sizeof b) != 0)
        return dbmar_fail(ctx, "dbmar.column.args");
    if (dbmar_parse_uint(ctx, a, &stmt) || dbmar_parse_index(ctx, b, 0, &index))
        return dbmar_fail(ctx, "dbmar.column.args");
    if (ctx->dbmar_backend->ops->column(ctx->dbmar_backend->state, stmt, index, ctx->out, ctx->pool,
                         ctx->panic_detail, sizeof ctx->panic_detail)) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbmar.column.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}
int flat_native_dbmar_finalize(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.finalize.args");
    if (ctx->dbmar_backend->ops->finalize(ctx->dbmar_backend->state, stmt, ctx->panic_detail,
                           sizeof ctx->panic_detail)) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                  : "dbmar.finalize.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dbmar_column_count(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    int count;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.columnCount.args");
    if (ctx->dbmar_backend->ops->column_count(ctx->dbmar_backend->state, stmt, &count, ctx->panic_detail,
                               sizeof ctx->panic_detail))
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                    : "dbmar.columnCount.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)count);
}

int flat_native_dbmar_column_name(FlatNativeCtx *ctx) {
    char buf[256], a[128], b[128];
    uint32_t stmt;
    int index;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend) || !ctx->pool)
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (dbmar_split_two(buf, a, sizeof a, b, sizeof b) != 0)
        return dbmar_fail(ctx, "dbmar.columnName.args");
    if (dbmar_parse_uint(ctx, a, &stmt) || dbmar_parse_index(ctx, b, 0, &index))
        return dbmar_fail(ctx, "dbmar.columnName.args");
    if (ctx->dbmar_backend->ops->column_name(ctx->dbmar_backend->state, stmt, index, ctx->out, ctx->pool,
                              ctx->panic_detail, sizeof ctx->panic_detail))
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbmar.columnName.failed");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbmar_column_names(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend) || !ctx->coll ||
        !ctx->pool)
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.columnNames.args");
    if (ctx->dbmar_backend->ops->column_names(ctx->dbmar_backend->state, stmt, ctx->coll, ctx->pool, ctx->out,
                               ctx->panic_detail, sizeof ctx->panic_detail))
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbmar.columnNames.failed");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbmar_row(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend) || !ctx->coll ||
        !ctx->pool)
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.row.args");
    if (ctx->dbmar_backend->ops->row(ctx->dbmar_backend->state, stmt, ctx->coll, ctx->pool, ctx->out, ctx->panic_detail,
                      sizeof ctx->panic_detail)) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbmar.row.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbmar_row_obj(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t stmt;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend) || !ctx->coll ||
        !ctx->pool)
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &stmt))
        return dbmar_fail(ctx, "dbmar.rowObj.args");
    if (ctx->dbmar_backend->ops->row_obj(ctx->dbmar_backend->state, stmt, ctx->coll, ctx->pool, ctx->out, ctx->panic_detail,
                          sizeof ctx->panic_detail)) {
        dbmar_capture_runtime_error(ctx);
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dbmar.rowObj.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dbmar_affected_rows(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t db_id;
    unsigned long long rows;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &db_id))
        return dbmar_fail(ctx, "dbmar.affectedRows.args");
    if (ctx->dbmar_backend->ops->affected_rows(ctx->dbmar_backend->state, db_id, &rows, ctx->panic_detail,
                                 sizeof ctx->panic_detail))
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbmar.affectedRows.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_number_set_for_slot_kind(ctx->out, FLAT_SLOT_TYPE_S64, 0, (int64_t)rows, 0.0);
}

int flat_native_dbmar_last_insert_id(FlatNativeCtx *ctx) {
    char arg[128];
    uint32_t db_id;
    unsigned long long rowid;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dbmar_backend || !flat_dbmar_backend_valid(ctx->dbmar_backend))
        return dbmar_fail(ctx, "dbmar.context");
    snprintf(arg, sizeof arg, "%s", ctx->inner);
    if (dbmar_parse_uint(ctx, flat_native_trim(arg), &db_id))
        return dbmar_fail(ctx, "dbmar.lastInsertId.args");
    if (ctx->dbmar_backend->ops->last_insert_id(ctx->dbmar_backend->state, db_id, &rowid, ctx->panic_detail,
                                  sizeof ctx->panic_detail))
        return dbmar_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail
                                                   : "dbmar.lastInsertId.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_number_set_for_slot_kind(ctx->out, FLAT_SLOT_TYPE_S64, 0, (int64_t)rowid, 0.0);
}
