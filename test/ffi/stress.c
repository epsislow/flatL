#include "flat_ffi_call.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

#define FFI_STRESS_THREADS 8
#define FFI_STRESS_CALLS 64

typedef struct StressWorker {
    FlatFfiCallManager *calls;
    FlatFfiSymbolHandle symbol;
    const FlatFfiSignature *signature;
    unsigned worker_id;
    int failed;
} StressWorker;

static void run_worker(StressWorker *w) {
    unsigned i;
    char error[256] = {0};
    for (i = 0; i < FFI_STRESS_CALLS; ++i) {
        FlatFfiValue args[2], result;
        FlatFfiCallHandle call = 0;
        int32_t a = (int32_t)(w->worker_id * 1000u + i);
        int32_t b = (int32_t)(i * 3u + 7u);
        args[0].s32 = a;
        args[1].s32 = b;
        if (flat_ffi_call_start(w->calls, w->symbol, w->signature,
                                args, 2, &call, error, sizeof(error)) != 0 || !call) {
            w->failed = 1;
            return;
        }
        if (flat_ffi_call_wait(w->calls, call, &result, error, sizeof(error)) != 0 ||
            result.s32 != a + b) {
            w->failed = 1;
            (void)flat_ffi_call_close(w->calls, call, error, sizeof(error));
            return;
        }
        if (flat_ffi_call_close(w->calls, call, error, sizeof(error)) != 0) {
            w->failed = 1;
            return;
        }
    }
}

#if defined(_WIN32)
static DWORD WINAPI stress_thread(LPVOID p) {
    run_worker((StressWorker *)p);
    return 0;
}
#else
static void *stress_thread(void *p) {
    run_worker((StressWorker *)p);
    return NULL;
}
#endif

int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiSignature *signature = NULL;
    FlatFfiLibraryStats stats;
    StressWorker workers[FFI_STRESS_THREADS];
    char error[256] = {0};
    unsigned i;
#if defined(_WIN32)
    HANDLE threads[FFI_STRESS_THREADS];
#else
    pthread_t threads[FFI_STRESS_THREADS];
#endif

    assert(libraries != NULL);
    calls = flat_ffi_call_manager_create(libraries);
    assert(calls != NULL);
    assert(flat_ffi_library_open(libraries, "bin/libflat_ffi_test.so", &library,
                                 error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(libraries, library, "flat_test_add", &symbol,
                                error, sizeof(error)) == 0);
    assert(flat_ffi_signature_parse("s32(s32, s32)", &signature,
                                    error, sizeof(error)) == 0);

    memset(workers, 0, sizeof(workers));
    for (i = 0; i < FFI_STRESS_THREADS; ++i) {
        workers[i].calls = calls;
        workers[i].symbol = symbol;
        workers[i].signature = signature;
        workers[i].worker_id = i;
#if defined(_WIN32)
        threads[i] = CreateThread(NULL, 0, stress_thread, &workers[i], 0, NULL);
        assert(threads[i] != NULL);
#else
        assert(pthread_create(&threads[i], NULL, stress_thread, &workers[i]) == 0);
#endif
    }
    for (i = 0; i < FFI_STRESS_THREADS; ++i) {
#if defined(_WIN32)
        assert(WaitForSingleObject(threads[i], INFINITE) == WAIT_OBJECT_0);
        CloseHandle(threads[i]);
#else
        assert(pthread_join(threads[i], NULL) == 0);
#endif
        assert(workers[i].failed == 0);
    }

    /* A completed call keeps its symbol/library generation pinned until close. */
    {
        FlatFfiValue args[2], result;
        FlatFfiCallHandle call = 0;
        args[0].s32 = 19;
        args[1].s32 = 23;
        assert(flat_ffi_call_start(calls, symbol, signature, args, 2, &call,
                                   error, sizeof(error)) == 0);
        assert(flat_ffi_symbol_close(libraries, symbol, error, sizeof(error)) == 0);
        assert(flat_ffi_library_close(libraries, library, error, sizeof(error)) == 0);
        assert(flat_ffi_library_stats(libraries, &stats) == 0);
        assert(stats.retired_generations == 1 && stats.active_pins == 1);
        assert(flat_ffi_call_wait(calls, call, &result, error, sizeof(error)) == 0);
        assert(result.s32 == 42);
        assert(flat_ffi_call_close(calls, call, error, sizeof(error)) == 0);
    }
    assert(flat_ffi_library_stats(libraries, &stats) == 0);
    assert(stats.retired_generations == 0 && stats.active_pins == 0);

    flat_ffi_signature_destroy(signature);
    flat_ffi_call_manager_destroy(calls);
    flat_ffi_library_manager_destroy(libraries);
    printf("ffi concurrency stress: OK (%u threads x %u calls)\n",
           FFI_STRESS_THREADS, FFI_STRESS_CALLS);
    return 0;
}
