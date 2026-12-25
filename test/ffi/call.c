#include "flat_ffi_call.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct ActivityProbe { int acquired; int released; uint64_t id; } ActivityProbe;
static int activity_acquire(void *context, uint64_t *out_id) {
    ActivityProbe *p = (ActivityProbe *)context;
    if (!p || !out_id || p->acquired || p->released) return -1;
    p->acquired++; p->id = 77; *out_id = p->id; return 0;
}
static void activity_release(void *context, uint64_t id) {
    ActivityProbe *p = (ActivityProbe *)context;
    assert(p && p->acquired == 1 && p->released == 0 && id == p->id);
    p->released++;
}

int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiSignature *signature = NULL;
    FlatFfiCallHandle call = 0;
    FlatFfiValue args[1], result1, result2;
    FlatFfiLibraryStats stats;
    char error[512] = {0};
    ActivityProbe activity = {0, 0, 0};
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
    assert(libraries != NULL);
    calls = flat_ffi_call_manager_create(libraries);
    assert(calls != NULL);
    assert(flat_ffi_call_manager_set_activity_hooks(calls, activity_acquire, activity_release, &activity) == 0);
    assert(flat_ffi_library_open(libraries, path, &library, error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(libraries, library, symbol_name, &symbol, error, sizeof(error)) == 0);
#if defined(_WIN32)
    assert(flat_ffi_signature_parse("u32()", &signature, error, sizeof(error)) == 0);
    assert(flat_ffi_call_start(calls, symbol, signature, NULL, 0, &call, error, sizeof(error)) == 0);
#else
    assert(flat_ffi_signature_parse("f64(f64)", &signature, error, sizeof(error)) == 0);
    args[0].f64 = 0.0;
    assert(flat_ffi_call_start(calls, symbol, signature, args, 1, &call, error, sizeof(error)) == 0);
#endif
    assert(call != 0);
    /* Active call pin must outlive both public handles. */
    assert(flat_ffi_symbol_close(libraries, symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_library_close(libraries, library, error, sizeof(error)) == 0);
    flat_ffi_signature_destroy(signature);
    signature = NULL;
    assert(flat_ffi_call_wait(calls, call, &result1, error, sizeof(error)) == 0);
    assert(activity.acquired == 1 && activity.released == 1);
    assert(flat_ffi_call_wait(calls, call, &result2, error, sizeof(error)) == 0);
#if defined(_WIN32)
    assert(result1.u32 == result2.u32);
#else
    assert(result1.f64 == 1.0 && result2.f64 == 1.0);
#endif
    assert(flat_ffi_library_stats(libraries, &stats) == 0);
    assert(stats.retired_generations == 1 && stats.active_pins == 1);
    assert(flat_ffi_call_close(calls, call, error, sizeof(error)) == 0);
    assert(flat_ffi_library_stats(libraries, &stats) == 0);
    assert(stats.retired_generations == 0 && stats.active_pins == 0);
    assert(flat_ffi_call_wait(calls, call, &result1, error, sizeof(error)) != 0);
    flat_ffi_call_manager_destroy(calls);
    flat_ffi_library_manager_destroy(libraries);
    puts("ffi call handles: OK");
    return 0;
}
