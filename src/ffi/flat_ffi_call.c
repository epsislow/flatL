#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_call.h"
#include <ffi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct FlatFfiCall FlatFfiCall;
typedef struct FlatFfiCallEntry { FlatFfiCallHandle id; FlatFfiCall *call; struct FlatFfiCallEntry *next; } FlatFfiCallEntry;

struct FlatFfiCall {
#if defined(_WIN32)
    CRITICAL_SECTION mutex;
    CONDITION_VARIABLE cond;
    HANDLE thread;
#else
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    pthread_t thread;
#endif
    int done;
    int failed;
    int joined;
    int sync_initialized;
    size_t references; /* active public wait operations; protected by manager mutex */
    char error[256];
    void *function;
    FlatFfiSymbolPin *symbol_pin;
    ffi_cif cif;
    ffi_type **ffi_args;
    void **ffi_values;
    size_t argc;
    FlatFfiValue *args;
    char **cstr_copies;
    FlatFfiType result_type;
    FlatFfiValue result;
    FlatFfiActivityRelease activity_release;
    void *activity_context;
    uint64_t activity_id;
};

struct FlatFfiCallManager {
#if defined(_WIN32)
    CRITICAL_SECTION mutex;
    CONDITION_VARIABLE cond;
#else
    pthread_mutex_t mutex;
    pthread_cond_t cond;
#endif
    FlatFfiLibraryManager *libraries;
    FlatFfiCallEntry *entries;
    uint64_t next_id;
    FlatFfiActivityAcquire activity_acquire;
    FlatFfiActivityRelease activity_release;
    void *activity_context;
};

static void seterr(char *e, size_t n, const char *s) { if (e && n) snprintf(e, n, "%s", s ? s : "ffi.call.error"); }
static void mgr_lock(FlatFfiCallManager *m) {
#if defined(_WIN32)
    EnterCriticalSection(&m->mutex);
#else
    (void)pthread_mutex_lock(&m->mutex);
#endif
}
static void mgr_unlock(FlatFfiCallManager *m) {
#if defined(_WIN32)
    LeaveCriticalSection(&m->mutex);
#else
    (void)pthread_mutex_unlock(&m->mutex);
#endif
}
static void mgr_cond_wait(FlatFfiCallManager *m) {
#if defined(_WIN32)
    (void)SleepConditionVariableCS(&m->cond, &m->mutex, INFINITE);
#else
    (void)pthread_cond_wait(&m->cond, &m->mutex);
#endif
}
static void mgr_cond_signal(FlatFfiCallManager *m) {
#if defined(_WIN32)
    WakeAllConditionVariable(&m->cond);
#else
    (void)pthread_cond_broadcast(&m->cond);
#endif
}
static void call_lock(FlatFfiCall *c) {
#if defined(_WIN32)
    EnterCriticalSection(&c->mutex);
#else
    (void)pthread_mutex_lock(&c->mutex);
#endif
}
static void call_unlock(FlatFfiCall *c) {
#if defined(_WIN32)
    LeaveCriticalSection(&c->mutex);
#else
    (void)pthread_mutex_unlock(&c->mutex);
#endif
}
static void call_signal(FlatFfiCall *c) {
#if defined(_WIN32)
    WakeAllConditionVariable(&c->cond);
#else
    (void)pthread_cond_broadcast(&c->cond);
#endif
}
static void call_wait_cond(FlatFfiCall *c) {
#if defined(_WIN32)
    (void)SleepConditionVariableCS(&c->cond, &c->mutex, INFINITE);
#else
    (void)pthread_cond_wait(&c->cond, &c->mutex);
#endif
}
static ffi_type *ffi_type_for(FlatFfiType t) {
    switch (t) {
        case FLAT_FFI_TYPE_VOID: return &ffi_type_void;
        case FLAT_FFI_TYPE_BOOL: return &ffi_type_uint8;
        case FLAT_FFI_TYPE_S16: return &ffi_type_sint16;
        case FLAT_FFI_TYPE_U16: return &ffi_type_uint16;
        case FLAT_FFI_TYPE_S32: return &ffi_type_sint32;
        case FLAT_FFI_TYPE_U32: return &ffi_type_uint32;
        case FLAT_FFI_TYPE_S64: return &ffi_type_sint64;
        case FLAT_FFI_TYPE_U64: return &ffi_type_uint64;
        case FLAT_FFI_TYPE_SX: return sizeof(intptr_t) == 8 ? &ffi_type_sint64 : &ffi_type_sint32;
        case FLAT_FFI_TYPE_UX: return sizeof(uintptr_t) == 8 ? &ffi_type_uint64 : &ffi_type_uint32;
        case FLAT_FFI_TYPE_F32: return &ffi_type_float;
        case FLAT_FFI_TYPE_F64: return &ffi_type_double;
        case FLAT_FFI_TYPE_PTR: case FLAT_FFI_TYPE_STR: case FLAT_FFI_TYPE_CSTR: return &ffi_type_pointer;
        default: return NULL;
    }
}
static void *value_address(FlatFfiValue *v, FlatFfiType t) {
    switch (t) {
        case FLAT_FFI_TYPE_BOOL: return &v->b;
        case FLAT_FFI_TYPE_S16: return &v->s16; case FLAT_FFI_TYPE_U16: return &v->u16;
        case FLAT_FFI_TYPE_S32: return &v->s32; case FLAT_FFI_TYPE_U32: return &v->u32;
        case FLAT_FFI_TYPE_S64: return &v->s64; case FLAT_FFI_TYPE_U64: return &v->u64;
        case FLAT_FFI_TYPE_SX: return &v->sX; case FLAT_FFI_TYPE_UX: return &v->uX;
        case FLAT_FFI_TYPE_F32: return &v->f32; case FLAT_FFI_TYPE_F64: return &v->f64;
        case FLAT_FFI_TYPE_PTR: return &v->ptr;
        case FLAT_FFI_TYPE_STR: return &v->str.data;
        case FLAT_FFI_TYPE_CSTR: return &v->cstr;
        default: return NULL;
    }
}
static void call_free(FlatFfiCall *c) {
    size_t i;
    if (!c) return;
    if (c->symbol_pin) flat_ffi_symbol_unpin(c->symbol_pin);
    if (c->cstr_copies) for (i = 0; i < c->argc; ++i) free(c->cstr_copies[i]);
    free(c->cstr_copies); free(c->ffi_values); free(c->ffi_args); free(c->args);
#if defined(_WIN32)
    if (c->sync_initialized) DeleteCriticalSection(&c->mutex);
#else
    if (c->sync_initialized) { pthread_cond_destroy(&c->cond); pthread_mutex_destroy(&c->mutex); }
#endif
    free(c);
}
static void call_execute(FlatFfiCall *c) {
    FlatFfiValue result;
    FlatFfiActivityRelease release_activity = c->activity_release;
    void *activity_context = c->activity_context;
    uint64_t activity_id = c->activity_id;
    memset(&result, 0, sizeof(result));
    ffi_call(&c->cif, FFI_FN(c->function), c->result_type == FLAT_FFI_TYPE_VOID ? NULL : &result, c->ffi_values);
    /* The native function can no longer issue callbacks. Release its runtime
       lease before publishing completion to waiters. */
    if (release_activity && activity_id) release_activity(activity_context, activity_id);
    call_lock(c); c->result = result; c->done = 1; call_signal(c); call_unlock(c);
}
#if defined(_WIN32)
static DWORD WINAPI call_worker(LPVOID p) { call_execute((FlatFfiCall *)p); return 0; }
#else
static void *call_worker(void *p) { call_execute((FlatFfiCall *)p); return NULL; }
#endif

FlatFfiCallManager *flat_ffi_call_manager_create(FlatFfiLibraryManager *libraries) {
    FlatFfiCallManager *m;
    if (!libraries) return NULL;
    m = (FlatFfiCallManager *)calloc(1, sizeof(*m)); if (!m) return NULL;
#if defined(_WIN32)
    InitializeCriticalSection(&m->mutex); InitializeConditionVariable(&m->cond);
#else
    if (pthread_mutex_init(&m->mutex, NULL) != 0) { free(m); return NULL; }
    if (pthread_cond_init(&m->cond, NULL) != 0) { pthread_mutex_destroy(&m->mutex); free(m); return NULL; }
#endif
    m->libraries = libraries; m->next_id = 1; return m;
}

int flat_ffi_call_manager_set_activity_hooks(FlatFfiCallManager *m,
        FlatFfiActivityAcquire acquire, FlatFfiActivityRelease release, void *context) {
    if (!m || (!!acquire != !!release)) return -1;
    mgr_lock(m);
    if (m->entries) { mgr_unlock(m); return -1; }
    m->activity_acquire = acquire;
    m->activity_release = release;
    m->activity_context = context;
    mgr_unlock(m);
    return 0;
}

int flat_ffi_call_start(FlatFfiCallManager *m, FlatFfiSymbolHandle symbol,
                        const FlatFfiSignature *sig, const FlatFfiValue *args,
                        size_t argc, FlatFfiCallHandle *out, char *error, size_t cap) {
    FlatFfiCall *c = NULL; FlatFfiCallEntry *entry = NULL; void *fn = NULL;
    size_t i; ffi_status fs;
    if (out) *out = 0;
    if (!m || !sig || !out || (argc && !args)) { seterr(error, cap, "ffi.call.invalid-argument"); return -1; }
    if (argc != flat_ffi_signature_arg_count(sig)) { seterr(error, cap, "ffi.call.argument-count-mismatch"); return -1; }
    c = (FlatFfiCall *)calloc(1, sizeof(*c)); entry = (FlatFfiCallEntry *)calloc(1, sizeof(*entry));
    if (!c || !entry) { seterr(error, cap, "ffi.out-of-memory"); goto fail; }
#if defined(_WIN32)
    InitializeCriticalSection(&c->mutex); InitializeConditionVariable(&c->cond); c->sync_initialized = 1;
#else
    if (pthread_mutex_init(&c->mutex, NULL) != 0) { seterr(error, cap, "ffi.call.mutex-init-failed"); goto fail_raw; }
    if (pthread_cond_init(&c->cond, NULL) != 0) { pthread_mutex_destroy(&c->mutex); seterr(error, cap, "ffi.call.cond-init-failed"); goto fail_raw; }
    c->sync_initialized = 1;
#endif
    c->argc = argc; c->result_type = flat_ffi_signature_result(sig);
    c->args = argc ? (FlatFfiValue *)calloc(argc, sizeof(*c->args)) : NULL;
    c->ffi_args = argc ? (ffi_type **)calloc(argc, sizeof(*c->ffi_args)) : NULL;
    c->ffi_values = argc ? (void **)calloc(argc, sizeof(*c->ffi_values)) : NULL;
    c->cstr_copies = argc ? (char **)calloc(argc, sizeof(*c->cstr_copies)) : NULL;
    if (argc && (!c->args || !c->ffi_args || !c->ffi_values || !c->cstr_copies)) { seterr(error, cap, "ffi.out-of-memory"); goto fail; }
    if (flat_ffi_symbol_pin(m->libraries, symbol, &c->symbol_pin, &fn, error, cap) != 0) goto fail;
    c->function = fn;
    for (i = 0; i < argc; ++i) {
        FlatFfiType t; (void)flat_ffi_signature_arg(sig, i, &t);
        c->ffi_args[i] = ffi_type_for(t);
        if (!c->ffi_args[i]) { seterr(error, cap, "ffi.call.unsupported-argument-type"); goto fail; }
        c->args[i] = args[i];
        if (t == FLAT_FFI_TYPE_BOOL) c->args[i].b = c->args[i].b ? 1 : 0;
        if (t == FLAT_FFI_TYPE_STR) {
            if (!args[i].str.data && args[i].str.length) { seterr(error, cap, "ffi.call.invalid-string"); goto fail; }
            c->cstr_copies[i] = (char *)malloc(args[i].str.length ? args[i].str.length : 1);
            if (!c->cstr_copies[i]) { seterr(error, cap, "ffi.out-of-memory"); goto fail; }
            if (args[i].str.length) memcpy(c->cstr_copies[i], args[i].str.data, args[i].str.length);
            c->args[i].str.data = c->cstr_copies[i];
            c->args[i].ptr = c->cstr_copies[i];
        } else if (t == FLAT_FFI_TYPE_CSTR) {
            const char *s = args[i].cstr; size_t n;
            if (!s) { seterr(error, cap, "ffi.call.null-cstr"); goto fail; }
            n = strlen(s);
            c->cstr_copies[i] = (char *)malloc(n + 1); if (!c->cstr_copies[i]) { seterr(error, cap, "ffi.out-of-memory"); goto fail; }
            memcpy(c->cstr_copies[i], s, n + 1); c->args[i].cstr = c->cstr_copies[i];
        }
        c->ffi_values[i] = value_address(&c->args[i], t);
    }
    if (argc > UINT_MAX) { seterr(error, cap, "ffi.call.too-many-arguments"); goto fail; }
    fs = ffi_prep_cif(&c->cif, FFI_DEFAULT_ABI, (unsigned)argc,
                      ffi_type_for(c->result_type), c->ffi_args);
    if (fs != FFI_OK) { seterr(error, cap, "ffi.call.signature-not-supported-by-platform-abi"); goto fail; }
    mgr_lock(m);
    if (m->activity_acquire) {
        c->activity_release = m->activity_release;
        c->activity_context = m->activity_context;
        if (c->activity_release && m->activity_acquire(m->activity_context, &c->activity_id) != 0) {
            c->activity_release = NULL;
            c->activity_context = NULL;
            mgr_unlock(m);
            seterr(error, cap, "ffi.call.runtime-not-accepting-activity");
            goto fail;
        }
    }
    mgr_unlock(m);
#if defined(_WIN32)
    c->thread = CreateThread(NULL, 0, call_worker, c, 0, NULL);
    if (!c->thread) { seterr(error, cap, "ffi.call.thread-create-failed"); goto fail; }
#else
    if (pthread_create(&c->thread, NULL, call_worker, c) != 0) { seterr(error, cap, "ffi.call.thread-create-failed"); goto fail; }
#endif
    mgr_lock(m); entry->id = m->next_id++; if (!entry->id) entry->id = m->next_id++;
    entry->call = c; entry->next = m->entries; m->entries = entry; mgr_unlock(m);
    *out = entry->id; return 0;
fail:
    if (c) {
        /* A thread is only created after every fallible preparation step. */
        if (c->activity_release && c->activity_id)
            c->activity_release(c->activity_context, c->activity_id);
        c->activity_id = 0;
        call_free(c);
    }
    free(entry); return -1;
fail_raw:
    free(c); free(entry); return -1;
}

static FlatFfiCall *call_lookup(FlatFfiCallManager *m, FlatFfiCallHandle id) {
    FlatFfiCallEntry *e; FlatFfiCall *c = NULL;
    mgr_lock(m);
    for (e = m->entries; e; e = e->next) if (e->id == id) { c = e->call; ++c->references; break; }
    mgr_unlock(m); return c;
}
static void call_release(FlatFfiCallManager *m, FlatFfiCall *c) {
    mgr_lock(m); if (c->references) --c->references; mgr_cond_signal(m); mgr_unlock(m);
}
static int call_join(FlatFfiCall *c) {
    if (c->joined) return 0;
#if defined(_WIN32)
    if (WaitForSingleObject(c->thread, INFINITE) != WAIT_OBJECT_0) return -1;
    CloseHandle(c->thread); c->thread = NULL;
#else
    if (pthread_join(c->thread, NULL) != 0) return -1;
#endif
    c->joined = 1; return 0;
}
int flat_ffi_call_wait_typed(FlatFfiCallManager *m, FlatFfiCallHandle id,
                             FlatFfiValue *out, FlatFfiType *out_type,
                             char *error, size_t cap) {
    FlatFfiCall *c;
    if (!m || !id || !out) { seterr(error, cap, "ffi.call.invalid-handle-or-result"); return -1; }
    c = call_lookup(m, id); if (!c) { seterr(error, cap, "ffi.call.unknown-handle"); return -1; }
    call_lock(c); while (!c->done) call_wait_cond(c);
    if (c->failed) { seterr(error, cap, c->error); call_unlock(c); call_release(m, c); return -1; }
    *out = c->result;
    if (out_type) *out_type = c->result_type;
    call_unlock(c); call_release(m, c); return 0;
}
int flat_ffi_call_wait(FlatFfiCallManager *m, FlatFfiCallHandle id, FlatFfiValue *out,
                       char *error, size_t cap) {
    return flat_ffi_call_wait_typed(m, id, out, NULL, error, cap);
}
int flat_ffi_call_close(FlatFfiCallManager *m, FlatFfiCallHandle id, char *error, size_t cap) {
    FlatFfiCallEntry **p, *e; FlatFfiCall *c;
    if (!m || !id) { seterr(error, cap, "ffi.call.invalid-handle"); return -1; }
    mgr_lock(m); p = &m->entries; while (*p && (*p)->id != id) p = &(*p)->next;
    if (!*p) { mgr_unlock(m); seterr(error, cap, "ffi.call.unknown-handle"); return -1; }
    e = *p; *p = e->next; c = e->call;
    while (c->references != 0) mgr_cond_wait(m);
    mgr_unlock(m); free(e);
    call_lock(c); while (!c->done) call_wait_cond(c); call_unlock(c);
    if (call_join(c) != 0) { seterr(error, cap, "ffi.call.thread-join-failed"); return -1; }
    call_free(c); return 0;
}
void flat_ffi_call_manager_destroy(FlatFfiCallManager *m) {
    FlatFfiCallEntry *e, *next;
    if (!m) return;
    /* Detach public handles first, then drain operations that already looked
       them up.  A waiter owns a call reference until it has copied its result
       and no longer needs either the call or manager mutex. */
    mgr_lock(m);
    e = m->entries;
    m->entries = NULL;
    for (next = e; next; next = next->next) {
        while (next->call->references != 0)
            mgr_cond_wait(m);
    }
    mgr_unlock(m);
    while (e) {
        next = e->next;
        call_lock(e->call); while (!e->call->done) call_wait_cond(e->call); call_unlock(e->call);
        (void)call_join(e->call); call_free(e->call); free(e); e = next;
    }
#if defined(_WIN32)
    DeleteCriticalSection(&m->mutex);
#else
    pthread_cond_destroy(&m->cond); pthread_mutex_destroy(&m->mutex);
#endif
    free(m);
}

int flat_ffi_call_result_type(FlatFfiCallManager *m, FlatFfiCallHandle id,
                              FlatFfiType *out, char *error, size_t cap) {
    FlatFfiCall *c;
    if (!m || !id || !out) { seterr(error, cap, "ffi.call.invalid-handle"); return -1; }
    c = call_lookup(m, id);
    if (!c) { seterr(error, cap, "ffi.call.unknown-handle"); return -1; }
    *out = c->result_type;
    call_release(m, c);
    return 0;
}
