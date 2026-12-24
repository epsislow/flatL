#include "flat_ffi_library.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if !defined(_WIN32)
#include <pthread.h>
#endif

#if !defined(_WIN32)
typedef struct StressArgs { FlatFfiLibraryManager *manager; const char *path; int loops; } StressArgs;
static void *stress_open_close(void *opaque) {
    StressArgs *a = (StressArgs *)opaque;
    int i;
    for (i = 0; i < a->loops; ++i) {
        FlatFfiLibraryHandle h = 0;
        char e[256] = {0};
        assert(flat_ffi_library_open(a->manager, a->path, &h, e, sizeof(e)) == 0);
        assert(flat_ffi_library_close(a->manager, h, e, sizeof(e)) == 0);
    }
    return NULL;
}

typedef struct StartGate {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    unsigned ready;
    unsigned participants;
    int go;
} StartGate;

typedef enum RaceOperation {
    RACE_SYMBOL_PIN,
    RACE_SYMBOL_CLOSE,
    RACE_LIBRARY_CLOSE,
    RACE_SYMBOL_OPEN
} RaceOperation;

typedef struct RaceArgs {
    StartGate *gate;
    FlatFfiLibraryManager *manager;
    FlatFfiLibraryHandle library;
    FlatFfiSymbolHandle symbol;
    RaceOperation operation;
    int result;
    FlatFfiSymbolPin *pin;
    FlatFfiSymbolHandle opened_symbol;
    void *address;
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

static void *race_worker(void *opaque) {
    RaceArgs *a = (RaceArgs *)opaque;
    gate_wait(a->gate);
    switch (a->operation) {
        case RACE_SYMBOL_PIN:
            a->result = flat_ffi_symbol_pin(a->manager, a->symbol,
                                             &a->pin, &a->address,
                                             a->error, sizeof(a->error));
            break;
        case RACE_SYMBOL_CLOSE:
            a->result = flat_ffi_symbol_close(a->manager, a->symbol,
                                              a->error, sizeof(a->error));
            break;
        case RACE_LIBRARY_CLOSE:
            a->result = flat_ffi_library_close(a->manager, a->library,
                                               a->error, sizeof(a->error));
            break;
        case RACE_SYMBOL_OPEN:
            a->result = flat_ffi_symbol_open(a->manager, a->library, "cos",
                                             &a->opened_symbol,
                                             a->error, sizeof(a->error));
            break;
    }
    return NULL;
}

static void run_symbol_pin_close_races(FlatFfiLibraryManager *m,
                                       const char *path) {
    unsigned iteration;
    for (iteration = 0; iteration < 96; ++iteration) {
        FlatFfiLibraryHandle library = 0;
        FlatFfiSymbolHandle symbol = 0;
        FlatFfiLibraryStats stats;
        StartGate gate;
        RaceArgs args[3];
        pthread_t threads[3];
        unsigned i;
        char error[256] = {0};

        assert(flat_ffi_library_open(m, path, &library, error, sizeof(error)) == 0);
        assert(flat_ffi_symbol_open(m, library, "cos", &symbol,
                                    error, sizeof(error)) == 0);
        memset(&gate, 0, sizeof(gate));
        gate.participants = 3;
        assert(pthread_mutex_init(&gate.mutex, NULL) == 0);
        assert(pthread_cond_init(&gate.cond, NULL) == 0);
        memset(args, 0, sizeof(args));
        for (i = 0; i < 3; ++i) {
            args[i].gate = &gate;
            args[i].manager = m;
            args[i].library = library;
            args[i].symbol = symbol;
        }
        args[0].operation = RACE_SYMBOL_PIN;
        args[1].operation = RACE_SYMBOL_CLOSE;
        args[2].operation = RACE_LIBRARY_CLOSE;
        for (i = 0; i < 3; ++i)
            assert(pthread_create(&threads[i], NULL, race_worker, &args[i]) == 0);
        for (i = 0; i < 3; ++i) assert(pthread_join(threads[i], NULL) == 0);
        assert(args[1].result == 0 && args[2].result == 0);
        if (args[0].result == 0) {
            assert(args[0].pin != NULL && args[0].address != NULL);
            flat_ffi_symbol_unpin(args[0].pin);
        } else {
            assert(args[0].pin == NULL && args[0].address == NULL);
        }
        assert(flat_ffi_library_stats(m, &stats) == 0);
        assert(stats.open_generations == 0 && stats.retired_generations == 0 &&
               stats.public_handles == 0 && stats.active_pins == 0);
        assert(pthread_cond_destroy(&gate.cond) == 0);
        assert(pthread_mutex_destroy(&gate.mutex) == 0);
    }
}

static void run_symbol_open_close_races(FlatFfiLibraryManager *m,
                                        const char *path) {
    unsigned iteration;
    for (iteration = 0; iteration < 96; ++iteration) {
        FlatFfiLibraryHandle library = 0;
        FlatFfiLibraryStats stats;
        StartGate gate;
        RaceArgs args[2];
        pthread_t threads[2];
        unsigned i;
        char error[256] = {0};

        assert(flat_ffi_library_open(m, path, &library, error, sizeof(error)) == 0);
        memset(&gate, 0, sizeof(gate));
        gate.participants = 2;
        assert(pthread_mutex_init(&gate.mutex, NULL) == 0);
        assert(pthread_cond_init(&gate.cond, NULL) == 0);
        memset(args, 0, sizeof(args));
        for (i = 0; i < 2; ++i) {
            args[i].gate = &gate;
            args[i].manager = m;
            args[i].library = library;
        }
        args[0].operation = RACE_SYMBOL_OPEN;
        args[1].operation = RACE_LIBRARY_CLOSE;
        for (i = 0; i < 2; ++i)
            assert(pthread_create(&threads[i], NULL, race_worker, &args[i]) == 0);
        for (i = 0; i < 2; ++i) assert(pthread_join(threads[i], NULL) == 0);
        assert(args[1].result == 0);
        if (args[0].result == 0) {
            assert(args[0].opened_symbol != 0);
            assert(flat_ffi_symbol_close(m, args[0].opened_symbol,
                                         error, sizeof(error)) == 0);
        } else {
            assert(args[0].opened_symbol == 0);
        }
        assert(flat_ffi_library_stats(m, &stats) == 0);
        assert(stats.open_generations == 0 && stats.retired_generations == 0 &&
               stats.public_handles == 0 && stats.active_pins == 0);
        assert(pthread_cond_destroy(&gate.cond) == 0);
        assert(pthread_mutex_destroy(&gate.mutex) == 0);
    }
}
#endif

int main(void) {
    FlatFfiLibraryManager *m = flat_ffi_library_manager_create();
    FlatFfiLibraryHandle a = 0, b = 0, c = 0;
    FlatFfiLibraryPin *pin = NULL, *bad_pin = NULL;
    FlatFfiSymbolPin *sym_pin = NULL;
    FlatFfiSymbolHandle sym = 0, bad_sym = 0;
    void *sym_addr = NULL;
    FlatFfiLibraryStats st;
    char err[512] = {0};
    assert(m != NULL);

#if defined(__ANDROID__)
    /* Android/Bionic does not use glibc's soname libm.so.6. */
    const char *path = "libm.so";
#elif defined(__APPLE__)
    const char *path = "/usr/lib/libSystem.B.dylib";
#elif defined(__linux__)
    const char *path = "libm.so.6";
#else
    const char *path = "kernel32.dll";
#endif

    if (flat_ffi_library_open(m, path, &a, err, sizeof(err)) != 0) {
        fprintf(stderr, "ffi test: cannot open '%s': %s\\n", path,
                err[0] ? err : "unknown loader error");
        return 1;
    }
    if (flat_ffi_library_open(m, path, &b, err, sizeof(err)) != 0) {
        fprintf(stderr, "ffi test: second open of '%s' failed: %s\\n", path,
                err[0] ? err : "unknown loader error");
        return 1;
    }
    assert(a != b);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 1 && st.public_handles == 2);

    assert(flat_ffi_library_pin(m, a, &pin, err, sizeof(err)) == 0);
#if defined(_WIN32)
    assert(flat_ffi_symbol_open(m, a, "GetCurrentProcessId", &sym, err, sizeof(err)) == 0);
#else
    assert(flat_ffi_symbol_open(m, a, "cos", &sym, err, sizeof(err)) == 0);
#endif
    assert(sym != 0);
    assert(flat_ffi_symbol_address(m, sym, &sym_addr, err, sizeof(err)) == 0);
    assert(sym_addr != NULL);
    {
        void *pinned_addr = NULL;
        assert(flat_ffi_symbol_pin(m, sym, &sym_pin, &pinned_addr, err, sizeof(err)) == 0);
        assert(sym_pin != NULL && pinned_addr == sym_addr);
    }
#if defined(_WIN32)
    assert(flat_ffi_symbol_open(m, a, "FlatL_Missing_FFI_Test_Symbol", &bad_sym, err, sizeof(err)) != 0);
#else
    assert(flat_ffi_symbol_open(m, a, "FlatL_Missing_FFI_Test_Symbol", &bad_sym, err, sizeof(err)) != 0);
#endif
    assert(bad_sym == 0);
    assert(flat_ffi_library_close(m, a, err, sizeof(err)) == 0);
    assert(flat_ffi_library_close(m, a, err, sizeof(err)) != 0);
    assert(flat_ffi_library_pin(m, a, &bad_pin, err, sizeof(err)) != 0);
    assert(bad_pin == NULL);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 1 && st.public_handles == 1 && st.active_pins == 3);

    /* Closing the final public handle retires the pinned generation. */
    assert(flat_ffi_library_close(m, b, err, sizeof(err)) == 0);
    /* A resolved symbol independently pins its retired library generation. */
    assert(flat_ffi_symbol_address(m, sym, &sym_addr, err, sizeof(err)) == 0);
    assert(sym_addr != NULL);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 0 && st.retired_generations == 1 && st.active_pins == 3);
    assert(flat_ffi_symbol_close(m, sym, err, sizeof(err)) == 0);
    assert(flat_ffi_symbol_close(m, sym, err, sizeof(err)) != 0);
    /* The independent symbol pin keeps the address/library alive after the
       public symbol handle is closed. This is the FFI4 call-start guarantee. */
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.retired_generations == 1 && st.active_pins == 2);
    flat_ffi_symbol_unpin(sym_pin);
    sym_pin = NULL;
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.retired_generations == 1 && st.active_pins == 1);

    /* Reopen creates a new generation while the retired one remains pinned. */
    assert(flat_ffi_library_open(m, path, &c, err, sizeof(err)) == 0);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 1 && st.retired_generations == 1 && st.public_handles == 1);

    flat_ffi_library_unpin(pin);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 1 && st.retired_generations == 0 && st.active_pins == 0);

    assert(flat_ffi_library_close(m, c, err, sizeof(err)) == 0);
    assert(flat_ffi_library_stats(m, &st) == 0);
    assert(st.open_generations == 0 && st.retired_generations == 0 && st.public_handles == 0);

#if !defined(_WIN32)
    {
        pthread_t threads[8];
        StressArgs args;
        int i;
        run_symbol_pin_close_races(m, path);
        run_symbol_open_close_races(m, path);
        args.manager = m; args.path = path; args.loops = 200;
        for (i = 0; i < 8; ++i) assert(pthread_create(&threads[i], NULL, stress_open_close, &args) == 0);
        for (i = 0; i < 8; ++i) assert(pthread_join(threads[i], NULL) == 0);
        assert(flat_ffi_library_stats(m, &st) == 0);
        assert(st.open_generations == 0 && st.retired_generations == 0 && st.public_handles == 0);
    }
#endif
    flat_ffi_library_manager_destroy(m);
    puts("ffi library manager: OK (open/close stress + symbol pin/close races)");
    return 0;
}
