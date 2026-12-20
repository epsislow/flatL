#include "flat_dbmar_backend.h"
#include "flat_dbmar_wasm.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(FLAT_WITH_DBMAR_WASM) && FLAT_WITH_DBMAR_WASM

static char *wasm_dup_text(const char *text) {
    size_t n;
    char *copy;
    if (!text) return NULL;
    n = strlen(text);
    copy = (char *)malloc(n + 1);
    if (copy) memcpy(copy, text, n + 1);
    return copy;
}

typedef struct {
    FlatDbmarWasm *client;
    char *bridge_url;
    char *token;
} FlatDbmarWasmBackendState;

static void copy_error(char *out, unsigned long cap, const FlatDbmarWasmError *e, const char *fallback) {
    const char *s = (e && e->error[0]) ? e->error : fallback;
    if (out && cap) snprintf(out, (size_t)cap, "%s", s ? s : "DBMAR WASM operation failed");
}
static int ensure_client(FlatDbmarWasmBackendState *s, char *err, unsigned long cap) {
    FlatDbmarWasmError e;
    if (s->client) return 0;
    if (!s->bridge_url || !s->bridge_url[0] || !s->token || !s->token[0]) {
        copy_error(err, cap, NULL, "DBMAR WASM requires DBMAR_BRIDGE_URL and DBMAR_ADMIN_TOKEN");
        return -1;
    }
    memset(&e, 0, sizeof e);
    s->client = flat_dbmar_wasm_create(s->bridge_url, s->token, 15000, 4u * 1024u * 1024u, &e);
    if (!s->client) { copy_error(err, cap, &e, "cannot connect to DBMAR Bridge"); return -1; }
    return 0;
}
static void wasm_destroy(void *p) {
    FlatDbmarWasmBackendState *s = (FlatDbmarWasmBackendState *)p;
    if (!s) return;
    if (s->client) flat_dbmar_wasm_destroy(s->client);
    free(s->bridge_url); free(s->token); free(s);
}
static int w_open(void *p,const char*d,uint32_t*i,char*err,unsigned long cap) {
    FlatDbmarWasmBackendState*s=p; FlatDbmarWasmError e;
    if (!s || !d || !i || ensure_client(s,err,cap)) return -1;
    memset(&e,0,sizeof e); if(flat_dbmar_wasm_open(s->client,d,i,&e)){copy_error(err,cap,&e,"DBMAR Bridge open failed");return -1;} return 0;
}
static int w_close(void*p,uint32_t id,char*err,unsigned long cap){FlatDbmarWasmBackendState*s=p;FlatDbmarWasmError e;if(!s||ensure_client(s,err,cap))return -1;memset(&e,0,sizeof e);if(flat_dbmar_wasm_close(s->client,id,&e)){copy_error(err,cap,&e,"DBMAR Bridge close failed");return -1;}return 0;}
static int w_exec(void*p,uint32_t id,const char*q,char*err,unsigned long cap){FlatDbmarWasmBackendState*s=p;FlatDbmarWasmError e;if(!s||!q||ensure_client(s,err,cap))return -1;memset(&e,0,sizeof e);if(flat_dbmar_wasm_exec(s->client,id,q,&e)){copy_error(err,cap,&e,"DBMAR Bridge exec failed");return -1;}return 0;}
static int parse_response(const char *json, FlatStringPool *pool, FlatCollectionPool *coll,
                          FlatValue *root, FlatDbmarWasmError *e, char *err, unsigned long cap) {
    if (!json || !pool || !coll || !root || flat_json_parse(json, root, pool, coll) != 0 ||
        root->tag != VAL_OBJECT) {
        copy_error(err, cap, e, "invalid JSON response from DBMAR Bridge");
        return -1;
    }
    return 0;
}
static int response_value(const char *json, FlatStringPool *pool, FlatCollectionPool *coll,
                          FlatValue *out, FlatDbmarWasmError *e, char *err, unsigned long cap) {
    FlatValue root, value;
    if (parse_response(json, pool, coll, &root, e, err, cap) != 0 ||
        flat_obj_get(coll, root.u.coll_id, "value", &value) != 0) {
        copy_error(err, cap, e, "DBMAR Bridge response has no value");
        return -1;
    }
    *out = value;
    flat_value_retain(coll, pool, out);
    flat_value_release(coll, pool, &root);
    return 0;
}
static int wasm_reply_value(FlatDbmarWasmBackendState *s, uint32_t stmt, const char *op,
                            int index, int with_index, FlatStringPool *pool,
                            FlatCollectionPool *coll, FlatValue *out,
                            char *err, unsigned long cap) {
    FlatDbmarWasmError e; char *reply = NULL; int rc;
    memset(&e, 0, sizeof e);
    rc = flat_dbmar_wasm_metadata(s->client, stmt, op, index, &reply, &e);
    if (rc == 0) rc = response_value(reply, pool, coll, out, &e, err, cap);
    else copy_error(err, cap, &e, "DBMAR Bridge metadata request failed");
    (void)with_index;
    flat_dbmar_wasm_free(reply);
    return rc;
}
static int w_prepare(void *p, uint32_t db, const char *sql, uint32_t *stmt, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatDbmarWasmError e;
    if (!s || !sql || !stmt || ensure_client(s, err, cap)) return -1;
    memset(&e, 0, sizeof e);
    if (flat_dbmar_wasm_prepare(s->client, db, sql, stmt, &e) != 0) {
        copy_error(err, cap, &e, "DBMAR Bridge prepare failed"); return -1;
    }
    return 0;
}
static int w_bind(void *p, uint32_t stmt, int index, const FlatValue *value,
                  const FlatStringPool *pool, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatDbmarWasmError e;
    char *json;
    size_t value_len = 0, json_cap = 128;
    int rc;
    if (!s || !value || !pool || ensure_client(s, err, cap)) return -1;
    /* Native bind accepts strings up to the Flat string-pool limit. JSON
     * escaping can expand each input byte to six bytes (\u00XX), so size
     * the temporary request from the actual scalar value instead of imposing
     * the former unrelated 64 KiB WASM-only ceiling. */
    if (value->tag == VAL_STR_INLINE) {
        value_len = value->u.ins.len;
    } else if (value->tag == VAL_STR_REF) {
        if (!flat_pool_read(pool, value->u.ref_id, &value_len)) {
            copy_error(err, cap, NULL, "invalid DBMAR bind string reference");
            return -1;
        }
    }
    if (value_len > (SIZE_MAX - json_cap) / 6u) {
        copy_error(err, cap, NULL, "DBMAR bind value is too large to serialize");
        return -1;
    }
    json_cap += value_len * 6u;
    json = (char *)malloc(json_cap);
    if (!json) { copy_error(err, cap, NULL, "out of memory serializing DBMAR bind value"); return -1; }
    if (flat_json_stringify(value, (FlatStringPool *)pool, NULL, json, json_cap) != 0) {
        free(json);
        copy_error(err, cap, NULL, "DBMAR WASM bind currently requires a scalar value"); return -1;
    }
    memset(&e, 0, sizeof e);
    rc = flat_dbmar_wasm_bind_json(s->client, stmt, index, json, &e);
    free(json);
    if (rc != 0) { copy_error(err, cap, &e, "DBMAR Bridge bind failed"); return -1; }
    return 0;
}
static int w_step(void *p, uint32_t stmt, int *has_row, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatDbmarWasmError e; char *reply = NULL;
    FlatStringPool *pool; FlatCollectionPool *coll; FlatValue root, value; int rc = -1;
    if (!s || !has_row || ensure_client(s, err, cap)) return -1;
    pool = flat_pool_create(); coll = flat_coll_create();
    if (!pool || !coll) { if (pool) flat_pool_destroy(pool); if (coll) flat_coll_destroy(coll); copy_error(err, cap, NULL, "out of memory parsing DBMAR step response"); return -1; }
    memset(&e, 0, sizeof e);
    if (flat_dbmar_wasm_step(s->client, stmt, &reply, &e) != 0) copy_error(err, cap, &e, "DBMAR Bridge step failed");
    else if (parse_response(reply, pool, coll, &root, &e, err, cap) == 0 &&
             flat_obj_get(coll, root.u.coll_id, "hasRow", &value) == 0 && value.tag == VAL_BOOL) {
        *has_row = value.u.boolean; rc = 0;
    } else copy_error(err, cap, NULL, "DBMAR Bridge step response has no boolean hasRow");
    flat_dbmar_wasm_free(reply); flat_coll_destroy(coll); flat_pool_destroy(pool); return rc;
}
static int w_column(void *p, uint32_t stmt, int index, FlatValue *out,
                    FlatStringPool *pool, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatCollectionPool *coll; int rc;
    if (!s || !out || !pool || ensure_client(s, err, cap)) return -1;
    coll = flat_coll_create();
    if (!coll) { copy_error(err, cap, NULL, "out of memory parsing DBMAR column"); return -1; }
    rc = wasm_reply_value(s, stmt, "column", index, 1, pool, coll, out, err, cap);
    flat_coll_destroy(coll);
    return rc;
}
static int w_finalize(void *p, uint32_t stmt, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatDbmarWasmError e;
    if (!s || ensure_client(s, err, cap)) return -1;
    memset(&e, 0, sizeof e);
    if (flat_dbmar_wasm_finalize(s->client, stmt, &e) != 0) { copy_error(err, cap, &e, "DBMAR Bridge finalize failed"); return -1; }
    return 0;
}
static int w_count(void *p, uint32_t stmt, int *count, char *err, unsigned long cap) {
    FlatDbmarWasmBackendState *s = p; FlatDbmarWasmError e; char *reply = NULL;
    FlatStringPool *pool; FlatCollectionPool *coll; FlatValue value; int rc = -1;
    if (!s || !count || ensure_client(s, err, cap)) return -1;
    pool = flat_pool_create(); coll = flat_coll_create(); if (!pool || !coll) { if(pool)flat_pool_destroy(pool); if(coll)flat_coll_destroy(coll); copy_error(err,cap,NULL,"out of memory"); return -1; }
    memset(&e,0,sizeof e);
    if (flat_dbmar_wasm_metadata(s->client,stmt,"columnCount",0,&reply,&e)==0 && response_value(reply,pool,coll,&value,&e,err,cap)==0 && value.tag==VAL_NUMBER) { *count=(int)value.u.number.payload.f64; rc=0; }
    else if (e.error[0]) copy_error(err,cap,&e,"DBMAR Bridge columnCount failed");
    else copy_error(err,cap,NULL,"DBMAR Bridge columnCount response is not a number");
    flat_dbmar_wasm_free(reply); flat_coll_destroy(coll); flat_pool_destroy(pool); return rc;
}
static int w_name(void *p,uint32_t stmt,int index,FlatValue *out,FlatStringPool *pool,char *err,unsigned long cap) {
    FlatDbmarWasmBackendState *s=p; FlatCollectionPool *coll=flat_coll_create(); int rc;
    if(!s||!out||!pool||!coll||ensure_client(s,err,cap)){if(coll)flat_coll_destroy(coll);return -1;}
    rc=wasm_reply_value(s,stmt,"columnName",index,1,pool,coll,out,err,cap); flat_coll_destroy(coll); return rc;
}
static int w_names(void *p,uint32_t stmt,FlatCollectionPool *coll,FlatStringPool *pool,FlatValue *out,char *err,unsigned long cap) {
    FlatDbmarWasmBackendState *s=p; if(!s||!coll||!pool||!out||ensure_client(s,err,cap))return -1;
    return wasm_reply_value(s,stmt,"columnNames",0,0,pool,coll,out,err,cap);
}
static int w_row(void *p,uint32_t stmt,FlatCollectionPool *coll,FlatStringPool *pool,FlatValue *out,char *err,unsigned long cap) {
    FlatDbmarWasmBackendState *s=p; if(!s||!coll||!pool||!out||ensure_client(s,err,cap))return -1;
    return wasm_reply_value(s,stmt,"row",0,0,pool,coll,out,err,cap);
}
static int w_row_obj(void *p,uint32_t stmt,FlatCollectionPool *coll,FlatStringPool *pool,FlatValue *out,char *err,unsigned long cap) {
    FlatDbmarWasmBackendState *s=p; if(!s||!coll||!pool||!out||ensure_client(s,err,cap))return -1;
    return wasm_reply_value(s,stmt,"rowObj",0,0,pool,coll,out,err,cap);
}
static int w_counter(void *p,uint32_t db,const char *op,unsigned long long *out,char *err,unsigned long cap) {
    FlatDbmarWasmBackendState *s=p; FlatDbmarWasmError e; char *reply=NULL; FlatStringPool *pool; FlatCollectionPool *coll; FlatValue v; int rc=-1;
    if (!s || !out || ensure_client(s, err, cap)) return -1;
    pool = flat_pool_create();
    coll = flat_coll_create();
    if (!pool || !coll) {
        if (pool) flat_pool_destroy(pool);
        if (coll) flat_coll_destroy(coll);
        copy_error(err, cap, NULL, "out of memory");
        return -1;
    }
    memset(&e,0,sizeof e); if(flat_dbmar_wasm_counter(s->client,db,op,&reply,&e)==0&&response_value(reply,pool,coll,&v,&e,err,cap)==0){
        if(v.tag==VAL_NUMBER){*out=(unsigned long long)v.u.number.payload.f64;rc=0;}
        else if(v.tag==VAL_STR_INLINE){*out=strtoull(v.u.ins.bytes,NULL,10);rc=0;}
        else if(v.tag==VAL_STR_REF){size_t n=0;const uint8_t *b=flat_pool_read(pool,v.u.ref_id,&n);if(b){char tmp[64];if(n<sizeof tmp){memcpy(tmp,b,n);tmp[n]=0;*out=strtoull(tmp,NULL,10);rc=0;}}}
    } else if(e.error[0])copy_error(err,cap,&e,"DBMAR Bridge counter failed");
    else copy_error(err,cap,NULL,"DBMAR Bridge counter response is not an integer");
    flat_dbmar_wasm_free(reply);flat_coll_destroy(coll);flat_pool_destroy(pool);return rc;
}
static int w_affected(void*p,uint32_t d,unsigned long long*r,char*e,unsigned long z){return w_counter(p,d,"affectedRows",r,e,z);}
static int w_last(void*p,uint32_t d,unsigned long long*r,char*e,unsigned long z){return w_counter(p,d,"lastInsertId",r,e,z);}
static const FlatDbmarBackendOps wasm_ops={wasm_destroy,w_open,w_close,w_exec,w_prepare,w_bind,w_step,w_column,w_finalize,w_count,w_name,w_names,w_row,w_row_obj,w_affected,w_last};

int flat_dbmar_backend_wasm_init(FlatDbmarBackend *b,const char *url,const char *token,char *err,unsigned long cap){
    FlatDbmarWasmBackendState*s;
    if(!b)return -1;
    memset(b,0,sizeof *b);
    s=(FlatDbmarWasmBackendState*)calloc(1,sizeof *s);
    if(!s){copy_error(err,cap,NULL,"out of memory creating DBMAR WASM backend");return -1;}
    if(url && !(s->bridge_url=wasm_dup_text(url))){free(s);return -1;}
    if(token && !(s->token=wasm_dup_text(token))){free(s->bridge_url);free(s);return -1;}
    b->ops=&wasm_ops;b->state=s;return 0;
}
#endif
