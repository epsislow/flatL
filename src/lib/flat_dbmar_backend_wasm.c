#include "flat_dbmar_backend.h"
#include "flat_dbmar_wasm.h"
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
static int unsupported(char *err,unsigned long cap){copy_error(err,cap,NULL,"DBMAR WASM operation is not implemented in this stage");return -1;}
static int w_prepare(void*p,uint32_t d,const char*q,uint32_t*t,char*e,unsigned long z){(void)p;(void)d;(void)q;(void)t;return unsupported(e,z);}
static int w_bind(void*p,uint32_t t,int i,const FlatValue*v,const FlatStringPool*s,char*e,unsigned long z){(void)p;(void)t;(void)i;(void)v;(void)s;return unsupported(e,z);}
static int w_step(void*p,uint32_t t,int*r,char*e,unsigned long z){(void)p;(void)t;(void)r;return unsupported(e,z);}
static int w_column(void*p,uint32_t t,int i,FlatValue*v,FlatStringPool*s,char*e,unsigned long z){(void)p;(void)t;(void)i;(void)v;(void)s;return unsupported(e,z);}
static int w_finalize(void*p,uint32_t t,char*e,unsigned long z){(void)p;(void)t;return unsupported(e,z);}
static int w_count(void*p,uint32_t t,int*c,char*e,unsigned long z){(void)p;(void)t;(void)c;return unsupported(e,z);}
static int w_name(void*p,uint32_t t,int i,FlatValue*v,FlatStringPool*s,char*e,unsigned long z){(void)p;(void)t;(void)i;(void)v;(void)s;return unsupported(e,z);}
static int w_names(void*p,uint32_t t,FlatCollectionPool*c,FlatStringPool*s,FlatValue*v,char*e,unsigned long z){(void)p;(void)t;(void)c;(void)s;(void)v;return unsupported(e,z);}
static int w_row(void*p,uint32_t t,FlatCollectionPool*c,FlatStringPool*s,FlatValue*v,char*e,unsigned long z){(void)p;(void)t;(void)c;(void)s;(void)v;return unsupported(e,z);}
static int w_row_obj(void*p,uint32_t t,FlatCollectionPool*c,FlatStringPool*s,FlatValue*v,char*e,unsigned long z){(void)p;(void)t;(void)c;(void)s;(void)v;return unsupported(e,z);}
static int w_affected(void*p,uint32_t d,unsigned long long*r,char*e,unsigned long z){(void)p;(void)d;(void)r;return unsupported(e,z);}
static int w_last(void*p,uint32_t d,unsigned long long*r,char*e,unsigned long z){(void)p;(void)d;(void)r;return unsupported(e,z);}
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
