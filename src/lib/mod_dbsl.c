#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_dbsl_runtime.h"
#include <stdio.h>
#include <string.h>
static int dbsl_fail(FlatNativeCtx *ctx,const char *reason) { if(ctx&&ctx->io_status)*ctx->io_status=FLAT_IO_ERR; if(ctx&&reason)snprintf(ctx->panic_detail,sizeof(ctx->panic_detail),"%s",reason); return -1; }
static int dbsl_handle(FlatNativeCtx *ctx,const char *expr,uint32_t *id) { FlatValue v; double n; if(flat_native_parse_expr(ctx,expr,&v)!=0||v.tag!=VAL_NUMBER)return -1; n=flat_number_as_f64(&v); if(n<1||n>4294967295.0||n!=(double)(uint32_t)n)return -1; *id=(uint32_t)n; return 0; }
int flat_native_dbsl_open(FlatNativeCtx *ctx) {
 char arg[FGIR_MAX_LINE],path[4096]; FlatValue v; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); { char *p=flat_native_trim(arg); if(!*p||strchr(p,','))return dbsl_fail(ctx,"dbsl.open.args"); if(flat_native_parse_expr(ctx,p,&v)!=0||flat_value_get_cstr(&v,ctx->pool,path,sizeof(path))!=0)return dbsl_fail(ctx,"dbsl.open.path"); }
 if(flat_dbsl_open(ctx->dbsl,path,&id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0)return dbsl_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbsl.open.failed");
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_number(ctx->out,(double)id);
}
int flat_native_dbsl_close(FlatNativeCtx *ctx) {
 char arg[128]; uint32_t id;
 if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dbsl)return dbsl_fail(ctx,"dbsl.context");
 snprintf(arg,sizeof(arg),"%s",ctx->inner); if(dbsl_handle(ctx,flat_native_trim(arg),&id)!=0)return dbsl_fail(ctx,"dbsl.close.args");
 if(flat_dbsl_close(ctx->dbsl,id,ctx->panic_detail,sizeof(ctx->panic_detail))!=0)return dbsl_fail(ctx,ctx->panic_detail[0]?ctx->panic_detail:"dbsl.close.failed");
 *ctx->io_status=FLAT_IO_OK; return flat_value_set_bool(ctx->out,1);
}
