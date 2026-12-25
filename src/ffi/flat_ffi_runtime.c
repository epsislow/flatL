#include "flat_ffi_runtime.h"
#include "flat_runtime.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct FlatFfiSignatureEntry { uint64_t id; FlatFfiSignature *signature; struct FlatFfiSignatureEntry *next; };
struct FlatFfiCallbackEntry { uint64_t id; FlatFfiCallback *callback; struct FlatFfiCallbackEntry *next; };

static int ffi_activity_acquire(void *context, uint64_t *out_id) {
    return flat_runtime_activity_acquire((FlatRuntime *)context, out_id);
}
static void ffi_activity_release(void *context, uint64_t id) {
    (void)flat_runtime_activity_release((FlatRuntime *)context, id);
}
int flat_ffi_runtime_init_for_runtime(FlatFfiRuntime *r, struct FlatRuntime *owner) {
    if (!r) return -1;
    memset(r, 0, sizeof(*r));
    r->libraries = flat_ffi_library_manager_create();
    if (!r->libraries) return -1;
    r->calls = flat_ffi_call_manager_create(r->libraries);
    if (!r->calls) { flat_ffi_library_manager_destroy(r->libraries); memset(r,0,sizeof(*r)); return -1; }
    r->owner_runtime = owner;
    if (owner && flat_ffi_call_manager_set_activity_hooks(r->calls, ffi_activity_acquire,
            ffi_activity_release, owner) != 0) {
        flat_ffi_call_manager_destroy(r->calls);
        flat_ffi_library_manager_destroy(r->libraries);
        memset(r, 0, sizeof(*r));
        return -1;
    }
    r->next_signature = 1;
    r->next_callback = 1;
    return 0;
}
int flat_ffi_runtime_init(FlatFfiRuntime *r) {
    return flat_ffi_runtime_init_for_runtime(r, NULL);
}
void flat_ffi_runtime_destroy(FlatFfiRuntime *r) {
    FlatFfiSignatureEntry *e, *n;
    FlatFfiCallbackEntry *c, *cn;
    if (!r) return;
    /* Native workers may still enter callback trampolines. Join every worker
       before retiring callback closures; destroying callbacks first would
       leave a live C function with a freed executable trampoline. */
    if (r->calls) flat_ffi_call_manager_destroy(r->calls);
    r->calls = NULL;
    for (c = r->callbacks; c; c = cn) { cn=c->next; flat_ffi_callback_destroy(c->callback); free(c); }
    r->callbacks = NULL;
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
int flat_ffi_runtime_callback_add(FlatFfiRuntime *r, uint64_t signature_id,
                                  FlatFfiCallbackDispatch dispatch, void *user,
                                  uint64_t *out_id, char *error, size_t error_capacity) {
    FlatFfiCallbackEntry *entry;
    const FlatFfiSignature *signature;
    if (out_id) *out_id = 0;
    if (!r || !out_id || !dispatch || !(signature = flat_ffi_runtime_signature_get(r, signature_id))) {
        if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.callback.invalid-signature");
        return -1;
    }
    entry = (FlatFfiCallbackEntry *)calloc(1, sizeof(*entry));
    if (!entry) { if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.out-of-memory"); return -1; }
    if (flat_ffi_callback_create(signature, dispatch, user, &entry->callback, error, error_capacity) != 0) { free(entry); return -1; }
    entry->id = r->next_callback++;
    if (!entry->id || entry->id > UINT64_C(9007199254740991)) {
        flat_ffi_callback_destroy(entry->callback); free(entry);
        if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.callback.handle-exhausted");
        return -1;
    }
    entry->next = r->callbacks; r->callbacks = entry; *out_id = entry->id;
    return 0;
}
void *flat_ffi_runtime_callback_code(FlatFfiRuntime *r, uint64_t id) {
    FlatFfiCallbackEntry *entry;
    if (!r || !id) return NULL;
    for (entry = r->callbacks; entry; entry = entry->next)
        if (entry->id == id) return flat_ffi_callback_code(entry->callback);
    return NULL;
}
int flat_ffi_runtime_callback_close(FlatFfiRuntime *r, uint64_t id) {
    FlatFfiCallbackEntry **p, *entry;
    if (!r || !id) return -1;
    for (p = &r->callbacks; (entry = *p) != NULL; p = &entry->next) {
        if (entry->id == id) {
            *p = entry->next;
            flat_ffi_callback_destroy(entry->callback);
            free(entry);
            return 0;
        }
    }
    return -1;
}
