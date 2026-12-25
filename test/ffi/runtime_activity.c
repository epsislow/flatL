#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_ffi_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void run_mode(const char *fixture, FlatRuntimeShutdownMode mode,
                     FlatRuntimeShutdownStatus expected_status) {
    FlatRuntime *runtime;
    FlatFfiRuntime ffi;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiCallHandle call = 0, rejected_call = 0;
    uint64_t signature_id = 0;
    const FlatFfiSignature *signature;
    FlatFfiValue argument, result;
    char error[256] = {0};

    runtime = flat_runtime_create(NULL);
    assert(runtime != NULL);
    memset(&ffi, 0, sizeof(ffi));
    assert(flat_ffi_runtime_init_for_runtime(&ffi, runtime) == 0);
    assert(flat_ffi_runtime_signature_add(&ffi, "s32(s32)", &signature_id,
                                          error, sizeof(error)) == 0);
    signature = flat_ffi_runtime_signature_get(&ffi, signature_id);
    assert(signature != NULL);
    assert(flat_ffi_library_open(ffi.libraries, fixture, &library,
                                 error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(ffi.libraries, library,
                                "flat_ffi_fixture_slow_result", &symbol,
                                error, sizeof(error)) == 0);

    argument.s32 = 250;
    assert(flat_ffi_call_start(ffi.calls, symbol, signature, &argument, 1,
                               &call, error, sizeof(error)) == 0);
    assert(flat_runtime_activity_pending(runtime) == 1);
    assert(flat_runtime_shutdown_request(runtime, mode) == 0);
    assert(flat_runtime_shutdown_status(runtime) == expected_status);

    /* Admission is closed in both shutdown modes. Existing native work remains
       valid and keeps the owner runtime alive until its worker releases its lease. */
    assert(flat_ffi_call_start(ffi.calls, symbol, signature, &argument, 1,
                               &rejected_call, error, sizeof(error)) != 0);
    assert(rejected_call == 0);
    assert(flat_runtime_destroy(runtime) != 0);

    assert(flat_ffi_call_wait(ffi.calls, call, &result, error, sizeof(error)) == 0);
    assert(result.s32 == 73);
    assert(flat_runtime_activity_pending(runtime) == 0);
    assert(flat_ffi_call_close(ffi.calls, call, error, sizeof(error)) == 0);
    assert(flat_ffi_runtime_signature_close(&ffi, signature_id) == 0);
    assert(flat_ffi_symbol_close(ffi.libraries, symbol, error, sizeof(error)) == 0);
    assert(flat_ffi_library_close(ffi.libraries, library, error, sizeof(error)) == 0);

    /* The FFI runtime contains non-owning hooks to FlatRuntime. Destroy it
       before destroying the owner, even after all worker leases are released. */
    flat_ffi_runtime_destroy(&ffi);
    assert(flat_runtime_shutdown_status(runtime) == FLAT_RUNTIME_SHUTDOWN_COMPLETE);
    assert(flat_runtime_destroy(runtime) == 0);
}

int main(int argc, char **argv) {
    int i;
    assert(argc == 2);
    for (i = 0; i < 16; ++i) {
        run_mode(argv[1], FLAT_RUNTIME_SHUTDOWN_DRAIN,
                 FLAT_RUNTIME_SHUTDOWN_BLOCKED);
        run_mode(argv[1], FLAT_RUNTIME_SHUTDOWN_CANCEL,
                 FLAT_RUNTIME_SHUTDOWN_IN_PROGRESS);
    }
    puts("ffi runtime activity leases integrate with DRAIN/CANCEL: PASS");
    return 0;
}
