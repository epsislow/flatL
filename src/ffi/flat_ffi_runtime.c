#include "flat_ffi_runtime.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_number.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct FlatFfiSignatureEntry { uint64_t id; FlatFfiSignature *signature; struct FlatFfiSignatureEntry *next; };
struct FlatFfiCallbackEntry {
    uint64_t id;
    FlatFfiCallback *callback;
    void *owned_user;
    FlatRuntime *activity_runtime;
    uint64_t activity_id;
    int activity_active;
    struct FlatFfiCallbackEntry *next;
};

typedef struct FlatFfiTaskCallbackContext {
    FlatRuntime *runtime;
    uint64_t source_id;
    FlatFfiType *argument_types;
    size_t argument_count;
} FlatFfiTaskCallbackContext;

#define FLAT_FFI_CALLBACK_CSTR_MAX (1024u * 1024u)

static int ffi_task_callback_dispatch(void *user, void *result, void **arguments) {
    FlatFfiTaskCallbackContext *context = (FlatFfiTaskCallbackContext *)user;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue *items = NULL;
    FlatValue payload;
    uint32_t list_id = 0;
    size_t i;
    int rc = -1;
    (void)result;
    if (!context || !context->runtime || (context->argument_count && !arguments)) return -1;
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!coll || !pool) goto done;
    if (context->argument_count) {
        items = (FlatValue *)calloc(context->argument_count, sizeof(*items));
        if (!items) goto done;
    }
    for (i = 0; i < context->argument_count; ++i) {
        FlatFfiType type = context->argument_types[i];
        void *arg = arguments[i];
        if (!arg) goto done;
        switch (type) {
            case FLAT_FFI_TYPE_BOOL: flat_value_set_bool(&items[i], *(uint8_t *)arg != 0); break;
            case FLAT_FFI_TYPE_S16: flat_number_set_whole_i64(&items[i], *(int16_t *)arg); break;
            case FLAT_FFI_TYPE_U16: flat_number_set_whole_u64(&items[i], *(uint16_t *)arg); break;
            case FLAT_FFI_TYPE_S32: flat_number_set_whole_i64(&items[i], *(int32_t *)arg); break;
            case FLAT_FFI_TYPE_U32: flat_number_set_whole_u64(&items[i], *(uint32_t *)arg); break;
            case FLAT_FFI_TYPE_S64: flat_number_set_whole_i64(&items[i], *(int64_t *)arg); break;
            case FLAT_FFI_TYPE_U64: flat_number_set_whole_u64(&items[i], *(uint64_t *)arg); break;
            case FLAT_FFI_TYPE_SX: flat_number_set_whole_i64(&items[i], (int64_t)*(intptr_t *)arg); break;
            case FLAT_FFI_TYPE_UX: flat_number_set_whole_u64(&items[i], (uint64_t)*(uintptr_t *)arg); break;
            case FLAT_FFI_TYPE_F32: flat_number_set_decimal_f32(&items[i], *(float *)arg); break;
            case FLAT_FFI_TYPE_F64: flat_number_set_decimal_f64(&items[i], *(double *)arg); break;
            case FLAT_FFI_TYPE_PTR: {
                void *ptr = *(void **)arg;
                flat_number_set_whole_u64(&items[i], (uint64_t)(uintptr_t)ptr);
                break;
            }
            case FLAT_FFI_TYPE_STR: {
                /* STR carries an opaque pointer in callback direction; unlike CSTR,
                   it has no length metadata available to the trampoline. */
                void *ptr = *(void **)arg;
                flat_number_set_whole_u64(&items[i], (uint64_t)(uintptr_t)ptr);
                break;
            }
            case FLAT_FFI_TYPE_CSTR: {
                const char *text = *(const char **)arg;
                size_t n;
                uint32_t string_id;
                if (!text) { flat_value_set_null(&items[i]); break; }
                for (n = 0; n <= FLAT_FFI_CALLBACK_CSTR_MAX && text[n] != '\0'; ++n) { }
                if (n > FLAT_FFI_CALLBACK_CSTR_MAX || flat_pool_alloc_copy(pool, text, n, &string_id) != 0 ||
                    flat_value_set_str_ref(&items[i], string_id) != 0) goto done;
                flat_value_retain(coll, pool, &items[i]);
                break;
            }
            default: goto done;
        }
    }
    memset(&payload, 0, sizeof(payload));
    if (flat_list_build(coll, pool, items, (int)context->argument_count, &list_id) != 0 ||
        flat_value_set_list(&payload, list_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    /* The event broker deep-copies before returning. The callback never touches
       VM variables, bytecode, or scheduler-owned pools on this producer thread. */
    rc = flat_runtime_event_publish(context->runtime, context->source_id, "ffi", "callback",
                                    &payload, coll, pool, NULL) >= 0 ? 0 : -1;
done:
    free(items);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static void ffi_task_callback_context_destroy(void *user) {
    FlatFfiTaskCallbackContext *context = (FlatFfiTaskCallbackContext *)user;
    if (!context) return;
    free(context->argument_types);
    free(context);
}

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

static int ffi_callback_release_activity(FlatFfiCallbackEntry *entry) {
    int rc;
    if (!entry || !entry->activity_active) return 0;
    rc = flat_runtime_activity_release(entry->activity_runtime, entry->activity_id);
    if (rc == 0) {
        entry->activity_active = 0;
        entry->activity_id = 0;
        entry->activity_runtime = NULL;
    }
    return rc;
}

void flat_ffi_runtime_destroy(FlatFfiRuntime *r) {
    FlatFfiSignatureEntry *e, *n;
    FlatFfiCallbackEntry *c, *cn;
    if (!r) return;
    /* Join managed native workers before retiring callback closures. External
       producers retaining callback pointers must already be quiesced by the
       embedding before runtime destruction; retirement alone keeps a no-op
       trampoline safe, but final closure reclamation requires producer join. */
    if (r->calls) flat_ffi_call_manager_destroy(r->calls);
    r->calls = NULL;
    for (c = r->callbacks; c; c = cn) {
        cn = c->next;
        (void)flat_ffi_runtime_callback_retire(r, c->id);
        flat_ffi_callback_destroy(c->callback);
        ffi_task_callback_context_destroy(c->owned_user);
        free(c);
    }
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
    /* A registered callback is an outstanding external activity: native code
       may retain its pointer and invoke it after the ffi.start() worker exits. */
    if (r->owner_runtime) {
        if (flat_runtime_activity_acquire(r->owner_runtime, &entry->activity_id) != 0) {
            if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.callback.runtime-not-accepting-activity");
            free(entry);
            return -1;
        }
        entry->activity_runtime = r->owner_runtime;
        entry->activity_active = 1;
    }
    if (flat_ffi_callback_create(signature, dispatch, user, &entry->callback, error, error_capacity) != 0) {
        (void)ffi_callback_release_activity(entry);
        free(entry);
        return -1;
    }
    entry->id = r->next_callback++;
    if (!entry->id || entry->id > UINT64_C(9007199254740991)) {
        flat_ffi_callback_destroy(entry->callback);
        (void)ffi_callback_release_activity(entry);
        free(entry);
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
int flat_ffi_runtime_callback_retire(FlatFfiRuntime *r, uint64_t id) {
    FlatFfiCallbackEntry *entry;
    if (!r || !id) return -1;
    for (entry = r->callbacks; entry; entry = entry->next) {
        if (entry->id == id) {
            if (flat_ffi_callback_retire(entry->callback) != 0) return -1;
            if (r->owner_runtime)
                (void)flat_runtime_event_cancel_matching(r->owner_runtime, id, "ffi", NULL);
            return ffi_callback_release_activity(entry);
        }
    }
    return -1;
}

int flat_ffi_runtime_callback_close(FlatFfiRuntime *r, uint64_t id) {
    FlatFfiCallbackEntry **p, *entry;
    if (!r || !id) return -1;
    for (p = &r->callbacks; (entry = *p) != NULL; p = &entry->next) {
        if (entry->id == id) {
            if (flat_ffi_runtime_callback_retire(r, id) != 0) return -1;
            *p = entry->next;
            flat_ffi_callback_destroy(entry->callback);
            ffi_task_callback_context_destroy(entry->owned_user);
            free(entry);
            return 0;
        }
    }
    return -1;
}

int flat_ffi_runtime_task_callback_add(FlatFfiRuntime *r, uint64_t signature_id,
                                       uint64_t *out_id, char *error, size_t error_capacity) {
    const FlatFfiSignature *signature;
    FlatFfiTaskCallbackContext *context;
    FlatFfiCallbackEntry *entry;
    size_t i, count;
    if (out_id) *out_id = 0;
    if (!r || !r->owner_runtime || !out_id ||
        !(signature = flat_ffi_runtime_signature_get(r, signature_id))) {
        if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.callback.runtime-unavailable");
        return -1;
    }
    if (flat_ffi_signature_result(signature) != FLAT_FFI_TYPE_VOID) {
        if (error && error_capacity) snprintf(error, error_capacity, "%s", "ffi.callback.task-requires-void");
        return -1;
    }
    context = (FlatFfiTaskCallbackContext *)calloc(1, sizeof(*context));
    if (!context) return -1;
    context->runtime = r->owner_runtime;
    context->argument_count = count = flat_ffi_signature_arg_count(signature);
    if (count) {
        context->argument_types = (FlatFfiType *)calloc(count, sizeof(*context->argument_types));
        if (!context->argument_types) { ffi_task_callback_context_destroy(context); return -1; }
        for (i = 0; i < count; ++i) {
            if (flat_ffi_signature_arg(signature, i, &context->argument_types[i]) != 0) {
                ffi_task_callback_context_destroy(context); return -1;
            }
        }
    }
    if (flat_ffi_runtime_callback_add(r, signature_id, ffi_task_callback_dispatch,
                                      context, out_id, error, error_capacity) != 0) {
        ffi_task_callback_context_destroy(context);
        return -1;
    }
    context->source_id = *out_id;
    for (entry = r->callbacks; entry; entry = entry->next) {
        if (entry->id == *out_id) { entry->owned_user = context; return 0; }
    }
    (void)flat_ffi_runtime_callback_close(r, *out_id);
    ffi_task_callback_context_destroy(context);
    *out_id = 0;
    return -1;
}
