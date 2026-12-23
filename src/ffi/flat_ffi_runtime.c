#include "flat_ffi_runtime.h"
#include <stdlib.h>
#include <string.h>
struct FlatFfiSignatureEntry { uint64_t id; FlatFfiSignature *signature; struct FlatFfiSignatureEntry *next; };
int flat_ffi_runtime_init(FlatFfiRuntime *r) {
    if (!r) return -1;
    memset(r, 0, sizeof(*r));
    r->libraries = flat_ffi_library_manager_create();
    if (!r->libraries) return -1;
    r->calls = flat_ffi_call_manager_create(r->libraries);
    if (!r->calls) { flat_ffi_library_manager_destroy(r->libraries); memset(r,0,sizeof(*r)); return -1; }
    r->next_signature = 1;
    return 0;
}
void flat_ffi_runtime_destroy(FlatFfiRuntime *r) {
    FlatFfiSignatureEntry *e, *n;
    if (!r) return;
    if (r->calls) flat_ffi_call_manager_destroy(r->calls);
    for (e = r->signatures; e; e = n) { n=e->next; flat_ffi_signature_destroy(e->signature); free(e); }
    if (r->libraries) flat_ffi_library_manager_destroy(r->libraries);
    memset(r, 0, sizeof(*r));
}
int flat_ffi_runtime_signature_add(FlatFfiRuntime *r, const char *text, uint64_t *out, char *err, size_t cap) {
    FlatFfiSignatureEntry *e;
    if (out) *out=0;
    if (!r || !text || !out) return -1;
    e=(FlatFfiSignatureEntry *)calloc(1,sizeof(*e)); if(!e) return -1;
    if(flat_ffi_signature_parse(text,&e->signature,err,cap)!=0){free(e);return -1;}
    e->id=r->next_signature++; if(!e->id || e->id > UINT64_C(9007199254740991)){flat_ffi_signature_destroy(e->signature);free(e);return -1;}
    e->next=r->signatures;r->signatures=e;*out=e->id;return 0;
}
const FlatFfiSignature *flat_ffi_runtime_signature_get(FlatFfiRuntime *r,uint64_t id){FlatFfiSignatureEntry *e;if(!r||!id)return NULL;for(e=r->signatures;e;e=e->next)if(e->id==id)return e->signature;return NULL;}
int flat_ffi_runtime_signature_close(FlatFfiRuntime *r,uint64_t id){FlatFfiSignatureEntry **p,*e;if(!r||!id)return -1;for(p=&r->signatures;(e=*p)!=NULL;p=&e->next)if(e->id==id){*p=e->next;flat_ffi_signature_destroy(e->signature);free(e);return 0;}return -1;}
