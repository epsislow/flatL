#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_ffi_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int count_callback(void *user, void *result, void **arguments) {
    int *calls = (int *)user;
    (void)result;
    (void)arguments;
    (*calls)++;
    return 0;
}

typedef void (*VoidIntCallback)(int);

static void run_mode(const char *fixture, FlatRuntimeShutdownMode mode,
                     FlatRuntimeShutdownStatus expected_status) {
    FlatRuntime *runtime;
    FlatFfiRuntime ffi;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiCallHandle call = 0, rejected_call = 0;
    uint64_t signature_id = 0, callback_signature_id = 0, callback_id = 0;
    uint64_t rejected_callback_id = 0;
    const FlatFfiSignature *signature, *callback_signature;
    VoidIntCallback callback_code;
    int callback_calls = 0;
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
    assert(flat_ffi_runtime_signature_add(&ffi, "void(s32)", &callback_signature_id,
                                          error, sizeof(error)) == 0);
    callback_signature = flat_ffi_runtime_signature_get(&ffi, callback_signature_id);
    assert(callback_signature != NULL);
    assert(flat_ffi_runtime_callback_add(&ffi, callback_signature_id,
                                         count_callback, &callback_calls, &callback_id,
                                         error, sizeof(error)) == 0);
    callback_code = (VoidIntCallback)flat_ffi_runtime_callback_code(&ffi, callback_id);
    assert(callback_code != NULL);
    /* A callback registration pins its owner runtime independently of any
       ffi.start() worker, because native code may retain the pointer. */
    assert(flat_runtime_activity_pending(runtime) == 1);
    assert(flat_ffi_library_open(ffi.libraries, fixture, &library,
                                 error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(ffi.libraries, library,
                                "flat_ffi_fixture_slow_result", &symbol,
                                error, sizeof(error)) == 0);

    argument.s32 = 250;
    assert(flat_ffi_call_start(ffi.calls, symbol, signature, &argument, 1,
                               &call, error, sizeof(error)) == 0);
    assert(flat_runtime_activity_pending(runtime) == 2);
    assert(flat_runtime_shutdown_request(runtime, mode) == 0);
    assert(flat_runtime_shutdown_status(runtime) == expected_status);
    assert(flat_ffi_runtime_callback_add(&ffi, callback_signature_id,
                                         count_callback, &callback_calls,
                                         &rejected_callback_id,
                                         error, sizeof(error)) != 0);
    assert(rejected_callback_id == 0);

    /* Admission is closed in both shutdown modes. Existing native work and
       the retained callback keep the owner runtime alive until their leases
       are released. */
    assert(flat_ffi_call_start(ffi.calls, symbol, signature, &argument, 1,
                               &rejected_call, error, sizeof(error)) != 0);
    assert(rejected_call == 0);
    assert(flat_runtime_destroy(runtime) != 0);

    assert(flat_ffi_call_wait(ffi.calls, call, &result, error, sizeof(error)) == 0);
    assert(result.s32 == 73);
    /* The call worker has completed, but the retained callback pointer still
       owns one activity lease until explicit retirement. */
    assert(flat_runtime_activity_pending(runtime) == 1);
    /* The original native call has returned, but the callback remains valid
       and keeps the owner runtime alive until it is explicitly retired. */
    callback_code(19);
    assert(callback_calls == 1);
    assert(flat_ffi_runtime_callback_retire(&ffi, callback_id) == 0);
    assert(flat_runtime_activity_pending(runtime) == 0);
    callback_code(23); /* retired trampoline is still a safe no-op */
    assert(callback_calls == 1);
    assert(flat_ffi_runtime_callback_close(&ffi, callback_id) == 0);
    assert(flat_ffi_call_close(ffi.calls, call, error, sizeof(error)) == 0);
    assert(flat_ffi_runtime_signature_close(&ffi, callback_signature_id) == 0);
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
