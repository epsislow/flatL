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
        args.manager = m; args.path = path; args.loops = 200;
        for (i = 0; i < 8; ++i) assert(pthread_create(&threads[i], NULL, stress_open_close, &args) == 0);
        for (i = 0; i < 8; ++i) assert(pthread_join(threads[i], NULL) == 0);
        assert(flat_ffi_library_stats(m, &st) == 0);
        assert(st.open_generations == 0 && st.retired_generations == 0 && st.public_handles == 0);
    }
#endif
    flat_ffi_library_manager_destroy(m);
    puts("ffi library manager: OK");
    return 0;
}
