#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_call.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static long elapsed_ms(struct timespec a, struct timespec b) { return (b.tv_sec-a.tv_sec)*1000L+(b.tv_nsec-a.tv_nsec)/1000000L; }
int main(void) {
    FlatFfiLibraryManager *libraries = flat_ffi_library_manager_create();
    FlatFfiCallManager *calls;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiSignature *signature = NULL;
    FlatFfiValue args[3]; FlatFfiCallHandle call = 0;
    struct timespec before, after; char error[256] = {0};
    assert(libraries != NULL); calls = flat_ffi_call_manager_create(libraries); assert(calls != NULL);
    assert(flat_ffi_library_open(libraries, "bin/libflat_ffi_test.so", &library, error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(libraries, library, "flat_test_delayed_add", &symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_signature_parse("s32(s32, s32, s32)", &signature, error, sizeof(error)) == 0);
    memset(args, 0, sizeof(args)); args[0].s32=19; args[1].s32=23; args[2].s32=180;
    assert(flat_ffi_call_start(calls, symbol, signature, args, 3, &call, error, sizeof(error)) == 0);
    /* Required order: call manager first; it must wait for the active worker and release its pin. */
    assert(clock_gettime(CLOCK_MONOTONIC, &before) == 0); flat_ffi_call_manager_destroy(calls); assert(clock_gettime(CLOCK_MONOTONIC, &after) == 0);
    assert(elapsed_ms(before, after) >= 80);
    /* The library manager still owns the public symbol/library handles. */
    flat_ffi_library_manager_destroy(libraries); flat_ffi_signature_destroy(signature);
    puts("ffi manager teardown with active call and open handles: OK"); return 0;
}
