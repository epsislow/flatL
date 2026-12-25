#include "flat_native.h"
#include "flat_native_util.h"
#include "flat_ffi_runtime.h"
#include "flat_number.h"
#include "flat_value.h"
#include <math.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ffi_fail(FlatNativeCtx *c,const char *s){if(c&&c->io_status)*c->io_status=FLAT_IO_ERR;if(c&&s)snprintf(c->panic_detail,sizeof c->panic_detail,"%s",s);return -1;}
static int ffi_ok(FlatNativeCtx *c){if(c&&c->io_status)*c->io_status=FLAT_IO_OK;return 0;}
static int split_args(char *s,char **v,int max){int n=0,d=0;char q=0,*p,*start=s;for(p=s;*p;p++){if(q){if(*p==q&&(p==s||p[-1]!='\\'))q=0;continue;}if(*p=='\''||*p=='"'){q=*p;continue;}if(*p=='['||*p=='{'||*p=='(')d++;else if((*p==']'||*p=='}'||*p==')')&&d)d--;else if(*p==','&&!d){*p=0;if(n<max)v[n]=flat_native_trim(start);n++;start=p+1;}}if(*flat_native_trim(start)||n){if(n<max)v[n]=flat_native_trim(start);n++;}return n;}
static int parse_args(FlatNativeCtx *c,char **expr,int n,FlatValue *v){int i;memset(v,0,(size_t)n*sizeof(*v));for(i=0;i<n;i++)if(flat_native_parse_rhs(c,expr[i],&v[i])!=0){while(i--)flat_native_parse_rhs_release(c,&v[i]);return -1;}return 0;}
static void release_args(FlatNativeCtx *c,FlatValue *v,int n){int i;for(i=0;i<n;i++)flat_native_parse_rhs_release(c,&v[i]);}
static int value_u64(const FlatValue *v,uint64_t *out){double d;if(!v||!out||v->tag!=VAL_NUMBER)return -1;switch(flat_number_stor(v)){case FLAT_NUM_STOR_U8:*out=v->u.number.payload.u64&UINT8_MAX;return 0;case FLAT_NUM_STOR_U16:*out=v->u.number.payload.u64&UINT16_MAX;return 0;case FLAT_NUM_STOR_U32:*out=v->u.number.payload.u64&UINT32_MAX;return 0;case FLAT_NUM_STOR_U64:*out=v->u.number.payload.u64;return 0;case FLAT_NUM_STOR_S8:case FLAT_NUM_STOR_S16:case FLAT_NUM_STOR_S32:case FLAT_NUM_STOR_S64:if(v->u.number.payload.i64<0)return -1;*out=(uint64_t)v->u.number.payload.i64;return 0;default:d=flat_number_as_f64(v);if(!isfinite(d)||d<0||d>9007199254740991.0||floor(d)!=d)return -1;*out=(uint64_t)d;return 0;}}
static int value_i64(const FlatValue *v,int64_t *out){double d;if(!v||!out||v->tag!=VAL_NUMBER)return -1;switch(flat_number_stor(v)){case FLAT_NUM_STOR_S8:case FLAT_NUM_STOR_S16:case FLAT_NUM_STOR_S32:case FLAT_NUM_STOR_S64:*out=v->u.number.payload.i64;return 0;case FLAT_NUM_STOR_U8:case FLAT_NUM_STOR_U16:case FLAT_NUM_STOR_U32:case FLAT_NUM_STOR_U64:if(v->u.number.payload.u64>INT64_MAX)return -1;*out=(int64_t)v->u.number.payload.u64;return 0;default:d=flat_number_as_f64(v);if(!isfinite(d)||d<(double)INT64_MIN||d>(double)INT64_MAX||floor(d)!=d)return -1;*out=(int64_t)d;return 0;}}
static int value_string(FlatNativeCtx *c,const FlatValue *v,const char **p,size_t *n){if(v->tag==VAL_STR_INLINE){*p=v->u.ins.bytes;*n=v->u.ins.len;return 0;}if(v->tag==VAL_STR_REF){*p=(const char*)flat_pool_read(c->pool,v->u.ref_id,n);return *p?0:-1;}return -1;}
static int value_handle(const FlatValue *v,uint64_t *id){return value_u64(v,id)==0&&*id?0:-1;}
static int out_handle(FlatNativeCtx *c,uint64_t id){if(!c||!c->out||id>9007199254740991ULL)return ffi_fail(c,"ffi.handle.range");flat_number_set_whole_u64(c->out,id);return ffi_ok(c);}
static int get_runtime(FlatNativeCtx *c,FlatFfiRuntime **r){if(!c||!c->ffi)return ffi_fail(c,"ffi.runtime.unavailable");if(!c->ffi->libraries&&flat_ffi_runtime_init_for_runtime(c->ffi,c->runtime_context)!=0)return ffi_fail(c,"ffi.runtime.init-failed");*r=c->ffi;return 0;}
static int ffi_open(FlatNativeCtx *c){FlatFfiRuntime*r;FlatValue v;char raw[4096],*a[1];const char*p;size_t n;char*path;uint64_t id;char e[256]={0};int rc;memset(&v,0,sizeof v);if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.open.args");if(value_string(c,&v,&p,&n)||!n||memchr(p,0,n)){release_args(c,&v,1);return ffi_fail(c,"ffi.open.path");}path=(char*)malloc(n+1);if(!path){release_args(c,&v,1);return ffi_fail(c,"ffi.memory");}memcpy(path,p,n);path[n]=0;release_args(c,&v,1);rc=flat_ffi_library_open(r->libraries,path,&id,e,sizeof e);free(path);if(rc)return ffi_fail(c,e[0]?e:"ffi.open.failed");return out_handle(c,id);}
static int ffi_symbol(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v[2];char raw[4096],*a[2];const char*p;size_t n;char*name;uint64_t lib,sym;char e[256]={0};int rc;if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,2)!=2||parse_args(c,a,2,v))return ffi_fail(c,"ffi.symbol.args");if(value_handle(&v[0],&lib)||value_string(c,&v[1],&p,&n)||!n||memchr(p,0,n)){release_args(c,v,2);return ffi_fail(c,"ffi.symbol.args");}name=(char*)malloc(n+1);if(!name){release_args(c,v,2);return ffi_fail(c,"ffi.memory");}memcpy(name,p,n);name[n]=0;release_args(c,v,2);rc=flat_ffi_symbol_open(r->libraries,lib,name,&sym,e,sizeof e);free(name);if(rc)return ffi_fail(c,e[0]?e:"ffi.symbol.failed");return out_handle(c,sym);}
static int ffi_signature(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096];const char*p;size_t n;char*text;uint64_t id;char e[256]={0};if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.signature.args");if(value_string(c,&v,&p,&n)||!n||memchr(p,0,n)||n>=sizeof raw){release_args(c,&v,1);return ffi_fail(c,"ffi.signature.text");}text=(char*)malloc(n+1);if(!text){release_args(c,&v,1);return ffi_fail(c,"ffi.memory");}memcpy(text,p,n);text[n]=0;release_args(c,&v,1);if(flat_ffi_runtime_signature_add(r,text,&id,e,sizeof e)){free(text);return ffi_fail(c,e[0]?e:"ffi.signature.invalid");}free(text);return out_handle(c,id);}
static int ffi_start(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v[3],*items=NULL;char raw[4096],*a[3];uint64_t sym,sigid,call;const FlatFfiSignature*sig;size_t count,i;int len,rc;FlatFfiValue*args=NULL;char e[256]={0};if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,3)!=3||parse_args(c,a,3,v))return ffi_fail(c,"ffi.start.args");if(value_handle(&v[0],&sym)||value_handle(&v[1],&sigid)||v[2].tag!=VAL_LIST||flat_list_len(c->coll,v[2].u.coll_id,&len)!=0||len<0){release_args(c,v,3);return ffi_fail(c,"ffi.start.args");}sig=flat_ffi_runtime_signature_get(r,sigid);if(!sig){release_args(c,v,3);return ffi_fail(c,"ffi.signature.unknown-handle");}count=(size_t)len;if(count!=flat_ffi_signature_arg_count(sig)){release_args(c,v,3);return ffi_fail(c,"ffi.call.argument-count-mismatch");}if(count){items=(FlatValue*)calloc(count,sizeof(*items));args=(FlatFfiValue*)calloc(count,sizeof(*args));if(!items||!args){free(items);free(args);release_args(c,v,3);return ffi_fail(c,"ffi.memory");}}
for(i=0;i<count;i++){FlatFfiType t;const char*sp;size_t sn;int64_t si;uint64_t ui;double d;if(flat_list_get(c->coll,v[2].u.coll_id,(int)i,&items[i])||flat_ffi_signature_arg(sig,i,&t)){rc=-1;goto done;}switch(t){case FLAT_FFI_TYPE_BOOL:if(items[i].tag==VAL_BOOL)args[i].b=(uint8_t)(items[i].u.boolean!=0);else if(items[i].tag==VAL_NUMBER)args[i].b=(uint8_t)(flat_number_as_f64(&items[i])!=0);else{rc=-1;goto done;}break;case FLAT_FFI_TYPE_S16:if(value_i64(&items[i],&si)||si<INT16_MIN||si>INT16_MAX){rc=-1;goto done;}args[i].s16=(int16_t)si;break;case FLAT_FFI_TYPE_S32:if(value_i64(&items[i],&si)||si<INT32_MIN||si>INT32_MAX){rc=-1;goto done;}args[i].s32=(int32_t)si;break;case FLAT_FFI_TYPE_S64:if(value_i64(&items[i],&si)){rc=-1;goto done;}args[i].s64=si;break;case FLAT_FFI_TYPE_SX:if(value_i64(&items[i],&si)||si<(int64_t)INTPTR_MIN||si>(int64_t)INTPTR_MAX){rc=-1;goto done;}args[i].sX=(intptr_t)si;break;case FLAT_FFI_TYPE_U16:if(value_u64(&items[i],&ui)||ui>UINT16_MAX){rc=-1;goto done;}args[i].u16=(uint16_t)ui;break;case FLAT_FFI_TYPE_U32:if(value_u64(&items[i],&ui)||ui>UINT32_MAX){rc=-1;goto done;}args[i].u32=(uint32_t)ui;break;case FLAT_FFI_TYPE_U64:if(value_u64(&items[i],&ui)){rc=-1;goto done;}args[i].u64=ui;break;case FLAT_FFI_TYPE_UX:if(value_u64(&items[i],&ui)||ui>(uint64_t)UINTPTR_MAX){rc=-1;goto done;}args[i].uX=(uintptr_t)ui;break;case FLAT_FFI_TYPE_F32:case FLAT_FFI_TYPE_F64:if(items[i].tag!=VAL_NUMBER){rc=-1;goto done;}d=flat_number_as_f64(&items[i]);if(t==FLAT_FFI_TYPE_F32)args[i].f32=(float)d;else args[i].f64=d;break;case FLAT_FFI_TYPE_PTR:if(value_u64(&items[i],&ui)){rc=-1;goto done;}args[i].ptr=(void*)(uintptr_t)ui;break;case FLAT_FFI_TYPE_STR:case FLAT_FFI_TYPE_CSTR:if(value_string(c,&items[i],&sp,&sn)){rc=-1;goto done;}if(t==FLAT_FFI_TYPE_STR){args[i].str.data=sp;args[i].str.length=sn;}else{char*tmp=(char*)malloc(sn+1);if(!tmp){rc=-1;goto done;}memcpy(tmp,sp,sn);tmp[sn]=0;args[i].cstr=tmp;}break;default:rc=-1;goto done;}}
rc=flat_ffi_call_start(r->calls,sym,sig,args,count,&call,e,sizeof e);if(rc==0){free(items);free(args);release_args(c,v,3);return out_handle(c,call);}done:for(i=0;i<count;i++){if(flat_ffi_signature_arg(sig,i,(FlatFfiType[]){0})==0){FlatFfiType t;flat_ffi_signature_arg(sig,i,&t);if(t==FLAT_FFI_TYPE_CSTR)free((void*)args[i].cstr);}}free(items);free(args);release_args(c,v,3);return ffi_fail(c,e[0]?e:"ffi.start.argument-type");}
static int ffi_wait(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096];uint64_t id;FlatFfiValue result;FlatFfiType t;char e[256]={0};if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.wait.args");if(value_handle(&v,&id)){release_args(c,&v,1);return ffi_fail(c,"ffi.wait.handle");}release_args(c,&v,1);if(flat_ffi_call_wait_typed(r->calls,id,&result,&t,e,sizeof e))return ffi_fail(c,e[0]?e:"ffi.wait.failed");switch(t){case FLAT_FFI_TYPE_VOID:return flat_value_set_null(c->out)==0?ffi_ok(c):ffi_fail(c,"ffi.result");case FLAT_FFI_TYPE_BOOL:return flat_value_set_bool(c->out,result.b!=0)==0?ffi_ok(c):ffi_fail(c,"ffi.result");case FLAT_FFI_TYPE_S16:flat_number_set_whole_i64(c->out,result.s16);break;case FLAT_FFI_TYPE_U16:flat_number_set_whole_u64(c->out,result.u16);break;case FLAT_FFI_TYPE_S32:flat_number_set_whole_i64(c->out,result.s32);break;case FLAT_FFI_TYPE_U32:flat_number_set_whole_u64(c->out,result.u32);break;case FLAT_FFI_TYPE_S64:flat_number_set_whole_i64(c->out,result.s64);break;case FLAT_FFI_TYPE_U64:flat_number_set_whole_u64(c->out,result.u64);break;case FLAT_FFI_TYPE_SX:flat_number_set_whole_i64(c->out,(int64_t)result.sX);break;case FLAT_FFI_TYPE_UX:flat_number_set_whole_u64(c->out,(uint64_t)result.uX);break;case FLAT_FFI_TYPE_F32:flat_number_set_decimal_f32(c->out,result.f32);break;case FLAT_FFI_TYPE_F64:flat_number_set_decimal_f64(c->out,result.f64);break;case FLAT_FFI_TYPE_PTR:flat_number_set_whole_u64(c->out,(uint64_t)(uintptr_t)result.ptr);break;case FLAT_FFI_TYPE_STR:case FLAT_FFI_TYPE_CSTR:flat_number_set_whole_u64(c->out,(uint64_t)(uintptr_t)result.ptr);break;default:return ffi_fail(c,"ffi.result.type");}return ffi_ok(c);}
static int ffi_close_call(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096],e[256]={0};uint64_t id;if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.close.args");if(value_handle(&v,&id)){release_args(c,&v,1);return ffi_fail(c,"ffi.close.handle");}release_args(c,&v,1);if(flat_ffi_call_close(r->calls,id,e,sizeof e))return ffi_fail(c,e[0]?e:"ffi.close.failed");return ffi_ok(c);}
static int ffi_close_symbol(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096],e[256]={0};uint64_t id;if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.closeSymbol.args");if(value_handle(&v,&id)){release_args(c,&v,1);return ffi_fail(c,"ffi.closeSymbol.handle");}release_args(c,&v,1);if(flat_ffi_symbol_close(r->libraries,id,e,sizeof e))return ffi_fail(c,e[0]?e:"ffi.closeSymbol.failed");return ffi_ok(c);}
static int ffi_close_library(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096],e[256]={0};uint64_t id;if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.closeLibrary.args");if(value_handle(&v,&id)){release_args(c,&v,1);return ffi_fail(c,"ffi.closeLibrary.handle");}release_args(c,&v,1);if(flat_ffi_library_close(r->libraries,id,e,sizeof e))return ffi_fail(c,e[0]?e:"ffi.closeLibrary.failed");return ffi_ok(c);}
static int ffi_close_signature(FlatNativeCtx*c){FlatFfiRuntime*r;FlatValue v;char*a[1],raw[4096];uint64_t id;if(get_runtime(c,&r))return -1;snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");if(split_args(raw,a,1)!=1||parse_args(c,a,1,&v))return ffi_fail(c,"ffi.closeSignature.args");if(value_handle(&v,&id)){release_args(c,&v,1);return ffi_fail(c,"ffi.closeSignature.handle");}release_args(c,&v,1);if(flat_ffi_runtime_signature_close(r,id))return ffi_fail(c,"ffi.closeSignature.unknown-handle");return ffi_ok(c);}
int flat_native_ffi_open(FlatNativeCtx*c){return ffi_open(c);}int flat_native_ffi_symbol(FlatNativeCtx*c){return ffi_symbol(c);}int flat_native_ffi_signature(FlatNativeCtx*c){return ffi_signature(c);}int flat_native_ffi_start(FlatNativeCtx*c){return ffi_start(c);}int flat_native_ffi_wait(FlatNativeCtx*c){return ffi_wait(c);}int flat_native_ffi_close(FlatNativeCtx*c){return ffi_close_call(c);}int flat_native_ffi_close_symbol(FlatNativeCtx*c){return ffi_close_symbol(c);}int flat_native_ffi_close_library(FlatNativeCtx*c){return ffi_close_library(c);}int flat_native_ffi_close_signature(FlatNativeCtx*c){return ffi_close_signature(c);}


static int ffi_make_string(FlatNativeCtx *c,const char *s,size_t n,FlatValue *out){
    uint32_t id;
    if(n<=FLAT_INLINE_STR_MAX)return flat_value_set_str_inline(out,s,n);
    if(flat_pool_alloc_copy(c->pool,s,n,&id)!=0)return -1;
    return flat_value_set_str_ref(out,id);
}
static int ffi_export_object(FlatNativeCtx *c,const FlatFfiExportInfo *e,FlatValue *out){
    static const char keys[4][FLAT_OBJ_KEY_MAX+1]={"name","kind","address","size"};
    char address[2+sizeof(uintptr_t)*2+1],size[32];
    FlatValue vals[4];
    uint32_t id;
    snprintf(address,sizeof address,"0x%" PRIxPTR,e->address);
    snprintf(size,sizeof size,"%" PRIu64,e->size);
    memset(vals,0,sizeof vals);
    if(ffi_make_string(c,e->name,strlen(e->name),&vals[0]) ||
       ffi_make_string(c,e->kind,strlen(e->kind),&vals[1]) ||
       ffi_make_string(c,address,strlen(address),&vals[2]) ||
       ffi_make_string(c,size,strlen(size),&vals[3])) {
        return -1;
    }
    if(flat_obj_build(c->coll,c->pool,keys,vals,4,&id)!=0){
        return -1;
    }
    return flat_value_set_object(out,id);
}
static int ffi_exports_values(FlatNativeCtx *c,FlatFfiExportInfo *exports,size_t n,
                              const char *pattern,FlatValue *out){
    FlatValue *items=NULL;
    size_t i,count=0,matched=0;
    uint32_t id;
    for(i=0;i<n;i++)if(!pattern || strstr(exports[i].name,pattern))++matched;
    if(matched>FLAT_COLL_MAX_OBJECTS || matched>FLAT_LIST_MAX_ELEMS)return ffi_fail(c,"ffi.exports.too-many-symbols");
    if(matched){items=(FlatValue*)calloc(matched,sizeof(*items));if(!items)return ffi_fail(c,"ffi.memory");}
    for(i=0;i<n;i++){
        if(pattern && !strstr(exports[i].name,pattern))continue;
        if(ffi_export_object(c,&exports[i],&items[count])!=0){
            flat_coll_reap_idle(c->coll,c->pool);
            free(items);return ffi_fail(c,"ffi.exports.object-build");
        }
        ++count;
    }
    if(flat_list_build(c->coll,c->pool,items,(int)count,&id)!=0){
        flat_coll_reap_idle(c->coll,c->pool);
        free(items);return ffi_fail(c,"ffi.exports.list-build");
    }
    free(items);
    if(flat_value_set_list(out,id)!=0)return ffi_fail(c,"ffi.exports.result");
    return ffi_ok(c);
}
static int ffi_read_library_arg(FlatNativeCtx *c,FlatFfiRuntime **r,uint64_t *lib,
                                const char *raw,char **args,int argc,FlatValue *v){
    if(get_runtime(c,r))return -1;
    if(split_args((char*)raw,args,argc)!=argc || parse_args(c,args,argc,v))
        return ffi_fail(c,"ffi.exports.args");
    if(value_handle(&v[0],lib)){release_args(c,v,argc);return ffi_fail(c,"ffi.exports.library");}
    return 0;
}
static int ffi_get_exports(FlatNativeCtx *c,uint64_t lib,FlatFfiExportInfo **items,size_t *n){
    char e[256]={0};
    if(flat_ffi_library_exports(c->ffi->libraries,lib,items,n,e,sizeof e))
        return ffi_fail(c,e[0]?e:"ffi.exports.failed");
    return 0;
}
int flat_native_ffi_exports(FlatNativeCtx *c){
    FlatFfiRuntime*r;FlatValue v;char raw[4096],*a[1];uint64_t lib;
    FlatFfiExportInfo *items=NULL;size_t n=0;int rc;
    snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");
    if(ffi_read_library_arg(c,&r,&lib,raw,a,1,&v))return -1;
    rc=ffi_get_exports(c,lib,&items,&n);
    release_args(c,&v,1);
    if(rc)return -1;
    rc=ffi_exports_values(c,items,n,NULL,c->out);
    flat_ffi_library_exports_free(items,n);
    return rc;
}
static int ffi_two_string_args(FlatNativeCtx*c,uint64_t *lib,char **name,size_t *name_n,
                               FlatValue v[2]){
    const char *p;char raw[4096],*a[2];FlatFfiRuntime*r;
    snprintf(raw,sizeof raw,"%s",c->inner?c->inner:"");
    if(ffi_read_library_arg(c,&r,lib,raw,a,2,v))return -1;
    if(value_string(c,&v[1],&p,name_n)||!*name_n||memchr(p,0,*name_n)){
        release_args(c,v,2);return ffi_fail(c,"ffi.symbol-name");
    }
    *name=(char*)malloc(*name_n+1);
    if(!*name){release_args(c,v,2);return ffi_fail(c,"ffi.memory");}
    memcpy(*name,p,*name_n);(*name)[*name_n]=0;
    return 0;
}
int flat_native_ffi_symbol_info(FlatNativeCtx *c){
    uint64_t lib;char *name=NULL;size_t name_n=0,i,n=0;FlatValue v[2],obj;
    FlatFfiExportInfo *items=NULL;int rc=-1;
    if(ffi_two_string_args(c,&lib,&name,&name_n,v))return -1;
    if(ffi_get_exports(c,lib,&items,&n)==0){
        for(i=0;i<n;i++)if(strcmp(items[i].name,name)==0){
            rc=ffi_export_object(c,&items[i],&obj);
            if(rc==0)*c->out=obj;
            break;
        }
        if(i==n)rc=ffi_fail(c,"ffi.symbol-not-found");
        flat_ffi_library_exports_free(items,n);
    }
    free(name);release_args(c,v,2);
    return rc==0?ffi_ok(c):-1;
}
int flat_native_ffi_find(FlatNativeCtx *c){
    uint64_t lib;char *pattern=NULL;size_t pn=0,n=0;FlatValue v[2];FlatFfiExportInfo *items=NULL;int rc;
    if(ffi_two_string_args(c,&lib,&pattern,&pn,v))return -1;
    if(ffi_get_exports(c,lib,&items,&n)!=0){free(pattern);release_args(c,v,2);return -1;}
    rc=ffi_exports_values(c,items,n,pattern,c->out);
    flat_ffi_library_exports_free(items,n);free(pattern);release_args(c,v,2);
    return rc;
}
int flat_native_ffi_has_symbol(FlatNativeCtx *c){
    uint64_t lib;char *name=NULL;size_t nn=0,n=0,i;
    FlatValue v[2];FlatFfiExportInfo *items=NULL;int found=0;
    if(ffi_two_string_args(c,&lib,&name,&nn,v))return -1;
    /* Keep hasSymbol() consistent with exports() and symbolInfo(): it tests
       the library's enumerated exported dynamic symbols, rather than asking
       the platform loader to resolve a symbol independently. This matters on
       ELF platforms where loader lookup behavior can differ from the
       validated export-table view used by the metadata APIs. */
    if(ffi_get_exports(c,lib,&items,&n)!=0){
        free(name);release_args(c,v,2);return -1;
    }
    for(i=0;i<n;i++){
        if(items[i].name && strcmp(items[i].name,name)==0){found=1;break;}
    }
    flat_ffi_library_exports_free(items,n);
    free(name);release_args(c,v,2);
    if(flat_value_set_bool(c->out,found)!=0)return ffi_fail(c,"ffi.hasSymbol.result");
    return ffi_ok(c);
}


static int ffi_callback_handle_arg(FlatNativeCtx *c, uint64_t *id, const char *operation) {
    FlatValue value;
    char raw[4096], *args[1];
    memset(&value, 0, sizeof(value));
    snprintf(raw, sizeof(raw), "%s", c && c->inner ? c->inner : "");
    if (split_args(raw, args, 1) != 1 || parse_args(c, args, 1, &value) != 0)
        return ffi_fail(c, operation);
    if (value_handle(&value, id) != 0) {
        release_args(c, &value, 1);
        return ffi_fail(c, operation);
    }
    release_args(c, &value, 1);
    return 0;
}

int flat_native_ffi_callback_with_task(FlatNativeCtx *c) {
    FlatFfiRuntime *r;
    uint64_t signature_id, callback_id = 0;
    char error[256] = {0};
    if (get_runtime(c, &r) != 0) return -1;
    if (ffi_callback_handle_arg(c, &signature_id, "ffi.callbackWithTask.args") != 0) return -1;
    if (flat_ffi_runtime_task_callback_add(r, signature_id, &callback_id,
                                           error, sizeof(error)) != 0)
        return ffi_fail(c, error[0] ? error : "ffi.callbackWithTask.failed");
    return out_handle(c, callback_id);
}

int flat_native_ffi_callback_code(FlatNativeCtx *c) {
    FlatFfiRuntime *r;
    uint64_t callback_id;
    void *code;
    if (get_runtime(c, &r) != 0) return -1;
    if (ffi_callback_handle_arg(c, &callback_id, "ffi.callbackCode.args") != 0) return -1;
    code = flat_ffi_runtime_callback_code(r, callback_id);
    if (!code) return ffi_fail(c, "ffi.callbackCode.unknown-handle");
    flat_number_set_whole_u64(c->out, (uint64_t)(uintptr_t)code);
    return ffi_ok(c);
}

int flat_native_ffi_retire_callback(FlatNativeCtx *c) {
    FlatFfiRuntime *r;
    uint64_t callback_id;
    if (get_runtime(c, &r) != 0) return -1;
    if (ffi_callback_handle_arg(c, &callback_id, "ffi.retireCallback.args") != 0) return -1;
    if (flat_ffi_runtime_callback_retire(r, callback_id) != 0)
        return ffi_fail(c, "ffi.retireCallback.unknown-handle");
    return ffi_ok(c);
}

int flat_native_ffi_close_callback(FlatNativeCtx *c) {
    FlatFfiRuntime *r;
    uint64_t callback_id;
    if (get_runtime(c, &r) != 0) return -1;
    if (ffi_callback_handle_arg(c, &callback_id, "ffi.closeCallback.args") != 0) return -1;
    if (flat_ffi_runtime_callback_close(r, callback_id) != 0)
        return ffi_fail(c, "ffi.closeCallback.unknown-handle");
    return ffi_ok(c);
}
