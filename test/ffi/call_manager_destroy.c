#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_call.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>

typedef struct Waiter {
    FlatFfiCallManager *manager;
    FlatFfiCallHandle call;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int entered;
    int status;
    FlatFfiValue result;
    char error[256];
} Waiter;

static void *wait_worker(void *opaque) {
    Waiter *w = (Waiter *)opaque;
    pthread_mutex_lock(&w->mutex);
    w->entered = 1;
    pthread_cond_broadcast(&w->cond);
    pthread_mutex_unlock(&w->mutex);
    w->status = flat_ffi_call_wait(w->manager, w->call, &w->result,
                                   w->error, sizeof(w->error));
    return NULL;
}

static void short_pause(void) {
    struct timespec delay = {0, 30 * 1000 * 1000L};
    (void)nanosleep(&delay, NULL);
}

int main(int argc, char **argv) {
    FlatFfiLibraryManager *libraries;
    FlatFfiCallManager *manager;
    FlatFfiSignature *signature = NULL;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiCallHandle call = 0;
    FlatFfiValue argument;
    Waiter waiter;
    pthread_t thread;
    char error[256] = {0};
    int i;
    assert(argc == 2);
    for (i = 0; i < 32; ++i) {
        memset(&waiter, 0, sizeof(waiter));
        libraries = flat_ffi_library_manager_create();
        assert(libraries != NULL);
        manager = flat_ffi_call_manager_create(libraries);
        assert(manager != NULL);
        assert(flat_ffi_library_open(libraries, argv[1], &library, error, sizeof(error)) == 0);
        assert(flat_ffi_symbol_open(libraries, library, "flat_ffi_fixture_slow_result",
                                    &symbol, error, sizeof(error)) == 0);
        assert(flat_ffi_signature_parse("s32(s32)", &signature, error, sizeof(error)) == 0);
        argument.s32 = 180;
        assert(flat_ffi_call_start(manager, symbol, signature, &argument, 1,
                                   &call, error, sizeof(error)) == 0);
        assert(pthread_mutex_init(&waiter.mutex, NULL) == 0);
        assert(pthread_cond_init(&waiter.cond, NULL) == 0);
        waiter.manager = manager;
        waiter.call = call;
        assert(pthread_create(&thread, NULL, wait_worker, &waiter) == 0);
        pthread_mutex_lock(&waiter.mutex);
        while (!waiter.entered) pthread_cond_wait(&waiter.cond, &waiter.mutex);
        pthread_mutex_unlock(&waiter.mutex);
        /* Let wait() acquire its retained call reference before teardown. */
        short_pause();
        flat_ffi_call_manager_destroy(manager);
        assert(pthread_join(thread, NULL) == 0);
        assert(waiter.status == 0);
        assert(waiter.result.s32 == 73);
        assert(flat_ffi_symbol_close(libraries, symbol, error, sizeof(error)) == 0);
        assert(flat_ffi_library_close(libraries, library, error, sizeof(error)) == 0);
        flat_ffi_library_manager_destroy(libraries);
        flat_ffi_signature_destroy(signature);
        pthread_cond_destroy(&waiter.cond);
        pthread_mutex_destroy(&waiter.mutex);
        manager = NULL; libraries = NULL; signature = NULL;
        library = 0; symbol = 0; call = 0;
    }
    puts("ffi call manager destroy drains active waiters: PASS");
    return 0;
}
