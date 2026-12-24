#include "flat_ffi_call.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define RACE_ITERATIONS 96

typedef struct StartGate {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    unsigned ready;
    unsigned participants;
    int go;
} StartGate;

typedef struct RaceArgs {
    StartGate *gate;
    FlatFfiCallManager *calls;
    FlatFfiLibraryManager *libraries;
    FlatFfiLibraryHandle library;
    FlatFfiSymbolHandle symbol;
    FlatFfiSignature *signature;
    FlatFfiValue args[3];
    FlatFfiCallHandle call;
    int result;
    char error[256];
} RaceArgs;

static void gate_wait(StartGate *g) {
    assert(pthread_mutex_lock(&g->mutex) == 0);
    g->ready++;
    if (g->ready == g->participants) {
        g->go = 1;
        assert(pthread_cond_broadcast(&g->cond) == 0);
    }
    while (!g->go) assert(pthread_cond_wait(&g->cond, &g->mutex) == 0);
    assert(pthread_mutex_unlock(&g->mutex) == 0);
}

static void *start_worker(void *opaque) {
    RaceArgs *a = (RaceArgs *)opaque;
    gate_wait(a->gate);
    a->result = flat_ffi_call_start(a->calls, a->symbol, a->signature,
                                    a->args, 3, &a->call,
                                    a->error, sizeof(a->error));
    return NULL;
}

static void *close_symbol_worker(void *opaque) {
    RaceArgs *a = (RaceArgs *)opaque;
    gate_wait(a->gate);
    a->result = flat_ffi_symbol_close(a->libraries, a->symbol,
                                      a->error, sizeof(a->error));
    return NULL;
}

static void *close_library_worker(void *opaque) {
    RaceArgs *a = (RaceArgs *)opaque;
    gate_wait(a->gate);
    a->result = flat_ffi_library_close(a->libraries, a->library,
                                       a->error, sizeof(a->error));
    return NULL;
}

int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiSignature *signature = NULL;
    unsigned iteration;
    char error[256] = {0};

    assert(libraries != NULL);
    calls = flat_ffi_call_manager_create(libraries);
    assert(calls != NULL);
    assert(flat_ffi_signature_parse("s32(s32, s32, s32)", &signature,
                                    error, sizeof(error)) == 0);

    for (iteration = 0; iteration < RACE_ITERATIONS; ++iteration) {
        FlatFfiLibraryHandle library = 0;
        FlatFfiSymbolHandle symbol = 0;
        FlatFfiLibraryStats stats;
        StartGate gate;
        RaceArgs args[3];
        pthread_t threads[3];
        FlatFfiValue result;
        unsigned i;

        assert(flat_ffi_library_open(libraries, "bin/libflat_ffi_test.so",
                                     &library, error, sizeof(error)) == 0);
        assert(flat_ffi_symbol_open(libraries, library, "flat_test_delayed_add",
                                    &symbol, error, sizeof(error)) == 0);
        memset(&gate, 0, sizeof(gate));
        gate.participants = 3;
        assert(pthread_mutex_init(&gate.mutex, NULL) == 0);
        assert(pthread_cond_init(&gate.cond, NULL) == 0);
        memset(args, 0, sizeof(args));
        for (i = 0; i < 3; ++i) {
            args[i].gate = &gate;
            args[i].calls = calls;
            args[i].libraries = libraries;
            args[i].library = library;
            args[i].symbol = symbol;
            args[i].signature = signature;
            args[i].args[0].s32 = 19;
            args[i].args[1].s32 = 23;
            args[i].args[2].s32 = 1;
        }
        assert(pthread_create(&threads[0], NULL, start_worker, &args[0]) == 0);
        assert(pthread_create(&threads[1], NULL, close_symbol_worker, &args[1]) == 0);
        assert(pthread_create(&threads[2], NULL, close_library_worker, &args[2]) == 0);
        for (i = 0; i < 3; ++i) assert(pthread_join(threads[i], NULL) == 0);

        assert(args[1].result == 0);
        assert(args[2].result == 0);
        if (args[0].result == 0) {
            assert(args[0].call != 0);
            assert(flat_ffi_call_wait(calls, args[0].call, &result,
                                      error, sizeof(error)) == 0);
            assert(result.s32 == 42);
            assert(flat_ffi_call_close(calls, args[0].call,
                                       error, sizeof(error)) == 0);
        } else {
            assert(args[0].call == 0);
            assert(strcmp(args[0].error, "ffi.invalid-or-closed-symbol") == 0);
        }
        assert(flat_ffi_library_stats(libraries, &stats) == 0);
        assert(stats.open_generations == 0 && stats.retired_generations == 0 &&
               stats.public_handles == 0 && stats.active_pins == 0);
        assert(pthread_cond_destroy(&gate.cond) == 0);
        assert(pthread_mutex_destroy(&gate.mutex) == 0);
    }

    flat_ffi_signature_destroy(signature);
    flat_ffi_call_manager_destroy(calls);
    flat_ffi_library_manager_destroy(libraries);
    puts("ffi start/symbol-close/library-close races: OK");
    return 0;
}
