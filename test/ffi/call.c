#include "flat_ffi_call.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct ActivityProbe {
    int attempts;
    int acquired;
    int released;
    int reject;
    uint64_t next_id;
    uint64_t active[8];
#if defined(_WIN32)
    CRITICAL_SECTION mutex;
#else
    pthread_mutex_t mutex;
#endif
} ActivityProbe;
static void activity_lock(ActivityProbe *p) {
#if defined(_WIN32)
    EnterCriticalSection(&p->mutex);
#else
    (void)pthread_mutex_lock(&p->mutex);
#endif
}
static void activity_unlock(ActivityProbe *p) {
#if defined(_WIN32)
    LeaveCriticalSection(&p->mutex);
#else
    (void)pthread_mutex_unlock(&p->mutex);
#endif
}
static void activity_init(ActivityProbe *p) {
#if defined(_WIN32)
    InitializeCriticalSection(&p->mutex);
#else
    assert(pthread_mutex_init(&p->mutex, NULL) == 0);
#endif
}
static void activity_destroy(ActivityProbe *p) {
#if defined(_WIN32)
    DeleteCriticalSection(&p->mutex);
#else
    assert(pthread_mutex_destroy(&p->mutex) == 0);
#endif
}
static int activity_acquire(void *context, uint64_t *out_id) {
    ActivityProbe *p = (ActivityProbe *)context;
    size_t i;
    int result = -1;
    if (!p || !out_id) return -1;
    activity_lock(p);
    p->attempts++;
    if (p->reject) goto done;
    for (i = 0; i < sizeof(p->active) / sizeof(p->active[0]); ++i) {
        if (!p->active[i]) {
            uint64_t id = ++p->next_id;
            if (!id) id = ++p->next_id;
            p->active[i] = id;
            p->acquired++;
            *out_id = id;
            result = 0;
            break;
        }
    }
done:
    activity_unlock(p);
    return result;
}
static void activity_release(void *context, uint64_t id) {
    ActivityProbe *p = (ActivityProbe *)context;
    size_t i;
    int found = 0;
    assert(p && id != 0);
    activity_lock(p);
    for (i = 0; i < sizeof(p->active) / sizeof(p->active[0]); ++i) {
        if (p->active[i] == id) {
            p->active[i] = 0;
            p->released++;
            found = 1;
            break;
        }
    }
    activity_unlock(p);
    assert(found && "release must match exactly one outstanding activity lease");
}

int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiSignature *signature = NULL;
    FlatFfiCallHandle call = 0, call2 = 0;
    FlatFfiValue args[1], result1, result2;
    FlatFfiLibraryStats stats;
    char error[512] = {0};
    ActivityProbe activity = {0};
#if defined(_WIN32)
    const char *path = "kernel32.dll";
    const char *symbol_name = "GetCurrentProcessId";
#else
# if defined(__ANDROID__)
    const char *path = "libm.so";
# elif defined(__APPLE__)
    const char *path = "/usr/lib/libSystem.B.dylib";
# else
    const char *path = "libm.so.6";
# endif
    const char *symbol_name = "cos";
#endif
    activity_init(&activity);
    assert(libraries != NULL);
    calls = flat_ffi_call_manager_create(libraries);
    assert(calls != NULL);
    assert(flat_ffi_call_manager_set_activity_hooks(calls, activity_acquire, activity_release, &activity) == 0);
    assert(flat_ffi_library_open(libraries, path, &library, error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(libraries, library, symbol_name, &symbol, error, sizeof(error)) == 0);
#if defined(_WIN32)
    assert(flat_ffi_signature_parse("u32()", &signature, error, sizeof(error)) == 0);
#else
    assert(flat_ffi_signature_parse("f64(f64)", &signature, error, sizeof(error)) == 0);
    args[0].f64 = 0.0;
#endif
    /* Admission rejection must not create a worker or leak a lease. */
    activity.reject = 1;
#if defined(_WIN32)
    assert(flat_ffi_call_start(calls, symbol, signature, NULL, 0, &call, error, sizeof(error)) != 0);
#else
    assert(flat_ffi_call_start(calls, symbol, signature, args, 1, &call, error, sizeof(error)) != 0);
#endif
    assert(call == 0);
    assert(strstr(error, "runtime-not-accepting-activity") != NULL);
    assert(activity.attempts == 1 && activity.acquired == 0 && activity.released == 0);
    activity.reject = 0;
#if defined(_WIN32)
    assert(flat_ffi_call_start(calls, symbol, signature, NULL, 0, &call, error, sizeof(error)) == 0);
    assert(flat_ffi_call_start(calls, symbol, signature, NULL, 0, &call2, error, sizeof(error)) == 0);
#else
    assert(flat_ffi_call_start(calls, symbol, signature, args, 1, &call, error, sizeof(error)) == 0);
    assert(flat_ffi_call_start(calls, symbol, signature, args, 1, &call2, error, sizeof(error)) == 0);
#endif
    assert(call != 0 && call2 != 0 && call != call2);
    assert(activity.attempts == 3 && activity.acquired == 2);
    /* Active call pins must outlive both public handles. */
    assert(flat_ffi_symbol_close(libraries, symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_library_close(libraries, library, error, sizeof(error)) == 0);
    flat_ffi_signature_destroy(signature);
    signature = NULL;
    assert(flat_ffi_call_wait(calls, call, &result1, error, sizeof(error)) == 0);
    assert(flat_ffi_call_wait(calls, call2, &result2, error, sizeof(error)) == 0);
    assert(activity.acquired == 2 && activity.released == 2);
    assert(activity.active[0] == 0 && activity.active[1] == 0);
#if defined(_WIN32)
    assert(result1.u32 == result2.u32);
#else
    assert(result1.f64 == 1.0 && result2.f64 == 1.0);
#endif
    assert(flat_ffi_library_stats(libraries, &stats) == 0);
    assert(stats.retired_generations == 1 && stats.active_pins == 2);
    assert(flat_ffi_call_close(calls, call, error, sizeof(error)) == 0);
    assert(flat_ffi_call_close(calls, call2, error, sizeof(error)) == 0);
    assert(flat_ffi_library_stats(libraries, &stats) == 0);
    assert(stats.retired_generations == 0 && stats.active_pins == 0);
    assert(flat_ffi_call_wait(calls, call, &result1, error, sizeof(error)) != 0);
    flat_ffi_call_manager_destroy(calls);
    flat_ffi_library_manager_destroy(libraries);
    activity_destroy(&activity);
    puts("ffi call handles: OK");
    return 0;
}
