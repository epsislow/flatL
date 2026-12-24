#include "flat_ffi_call.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAITER_COUNT 4

typedef struct Waiter {
    FlatFfiCallManager *calls;
    FlatFfiCallHandle call;
    pthread_mutex_t *gate_mutex;
    pthread_cond_t *gate_cond;
    int *gate_open;
    int status;
    FlatFfiValue result;
    FlatFfiType result_type;
    char error[256];
} Waiter;

static void short_sleep_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }
}

static void *waiter_main(void *opaque) {
    Waiter *w = (Waiter *)opaque;
    pthread_mutex_lock(w->gate_mutex);
    while (!*w->gate_open) pthread_cond_wait(w->gate_cond, w->gate_mutex);
    pthread_mutex_unlock(w->gate_mutex);
    w->status = flat_ffi_call_wait_typed(w->calls, w->call, &w->result,
                                         &w->result_type, w->error,
                                         sizeof(w->error));
    return NULL;
}

int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiSignature *signature = NULL;
    FlatFfiCallHandle call = 0;
    FlatFfiValue args[3];
    pthread_t threads[WAITER_COUNT];
    Waiter waiters[WAITER_COUNT];
    pthread_mutex_t gate_mutex;
    pthread_cond_t gate_cond;
    int gate_open = 0;
    char error[256] = {0};
    int successes = 0;
    int i;

    assert(libraries != NULL);
    calls = flat_ffi_call_manager_create(libraries);
    assert(calls != NULL);
    assert(flat_ffi_library_open(libraries, "bin/libflat_ffi_test.so", &library,
                                 error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(libraries, library, "flat_test_delayed_add",
                                &symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_signature_parse("s32(s32, s32, s32)", &signature,
                                    error, sizeof(error)) == 0);
    args[0].s32 = 19;
    args[1].s32 = 23;
    args[2].s32 = 300;
    assert(flat_ffi_call_start(calls, symbol, signature, args, 3, &call,
                               error, sizeof(error)) == 0);

    assert(pthread_mutex_init(&gate_mutex, NULL) == 0);
    assert(pthread_cond_init(&gate_cond, NULL) == 0);
    memset(waiters, 0, sizeof(waiters));
    for (i = 0; i < WAITER_COUNT; ++i) {
        waiters[i].calls = calls;
        waiters[i].call = call;
        waiters[i].gate_mutex = &gate_mutex;
        waiters[i].gate_cond = &gate_cond;
        waiters[i].gate_open = &gate_open;
        assert(pthread_create(&threads[i], NULL, waiter_main, &waiters[i]) == 0);
    }

    pthread_mutex_lock(&gate_mutex);
    gate_open = 1;
    pthread_cond_broadcast(&gate_cond);
    pthread_mutex_unlock(&gate_mutex);

    /* Let waiters acquire public references while the native worker is asleep. */
    short_sleep_ms(30);
    assert(flat_ffi_call_close(calls, call, error, sizeof(error)) == 0);

    for (i = 0; i < WAITER_COUNT; ++i) {
        assert(pthread_join(threads[i], NULL) == 0);
        if (waiters[i].status == 0) {
            ++successes;
            assert(waiters[i].result.s32 == 42);
            assert(waiters[i].result_type == FLAT_FFI_TYPE_S32);
        } else {
            assert(strcmp(waiters[i].error, "ffi.call.unknown-handle") == 0);
        }
    }
    assert(successes > 0);

    /* The public handle is gone after close; stale waits must fail cleanly. */
    {
        FlatFfiValue result;
        FlatFfiType result_type;
        assert(flat_ffi_call_wait_typed(calls, call, &result, &result_type,
                                        error, sizeof(error)) != 0);
        assert(strcmp(error, "ffi.call.unknown-handle") == 0);
    }

    pthread_cond_destroy(&gate_cond);
    pthread_mutex_destroy(&gate_mutex);
    flat_ffi_signature_destroy(signature);
    flat_ffi_call_manager_destroy(calls);
    assert(flat_ffi_symbol_close(libraries, symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_library_close(libraries, library, error, sizeof(error)) == 0);
    flat_ffi_library_manager_destroy(libraries);
    puts("ffi call wait/close races: OK");
    return 0;
}
