#include "flat_ffi_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int callback_add(void *user, void *result, void **arguments) {
    int *calls = (int *)user;
    *(int *)result = *(int *)arguments[0] + *(int *)arguments[1];
    ++*calls;
    return 0;
}

int main(int argc, char **argv) {
    FlatFfiRuntime runtime;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    FlatFfiCallHandle call = 0;
    uint64_t callback_signature = 0, call_signature = 0, callback_id = 0;
    FlatFfiValue argument;
    char error[256] = {0};
    int callback_calls = 0;
    void *callback_code;

    assert(argc == 2);
    memset(&runtime, 0, sizeof(runtime));
    assert(flat_ffi_runtime_init(&runtime) == 0);
    assert(flat_ffi_runtime_signature_add(&runtime, "s32(s32, s32)",
        &callback_signature, error, sizeof(error)) == 0);
    assert(flat_ffi_runtime_signature_add(&runtime, "void(ptr)",
        &call_signature, error, sizeof(error)) == 0);
    assert(flat_ffi_runtime_callback_add(&runtime, callback_signature,
        callback_add, &callback_calls, &callback_id, error, sizeof(error)) == 0);
    callback_code = flat_ffi_runtime_callback_code(&runtime, callback_id);
    assert(callback_code != NULL);

    assert(flat_ffi_library_open(runtime.libraries, argv[1], &library,
        error, sizeof(error)) == 0);
    assert(flat_ffi_symbol_open(runtime.libraries, library,
        "flat_ffi_fixture_invoke_callback_later", &symbol,
        error, sizeof(error)) == 0);
    argument.ptr = callback_code;
    assert(flat_ffi_call_start(runtime.calls, symbol,
        flat_ffi_runtime_signature_get(&runtime, call_signature),
        &argument, 1, &call, error, sizeof(error)) == 0);

    /* Teardown must join native producers before freeing callback trampolines. */
    flat_ffi_runtime_destroy(&runtime);
    assert(callback_calls == 1);
    puts("ffi runtime teardown joins callback producers before freeing closures: PASS");
    return 0;
}
