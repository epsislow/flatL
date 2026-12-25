#include "flat_ffi_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int callback_add(void *user, void *result, void **arguments) {
    int *calls = (int *)user;
    *(int *)result = *(int *)arguments[0] + *(int *)arguments[1];
    (*calls)++;
    return 0;
}

int main(void) {
    FlatFfiRuntime runtime;
    FlatFfiLibraryHandle library = 0;
    FlatFfiSymbolHandle symbol = 0;
    const FlatFfiSignature *signature;
    char error[256] = {0};
    uint64_t sig1 = 0, sig2 = 0;
    FlatFfiValue result;
    uint64_t callback_id = 0;
    int callback_calls = 0;
    int (*callback_fn)(int, int);

    memset(&runtime, 0, sizeof(runtime));
    assert(flat_ffi_runtime_init(&runtime) == 0);

    /* Invalid signature text must not publish a handle. */
    assert(flat_ffi_runtime_signature_add(&runtime, "not-a-signature", &sig1,
                                          error, sizeof(error)) != 0);
    assert(sig1 == 0);

    assert(flat_ffi_runtime_signature_add(&runtime, "s32(s32, s32)", &sig1,
                                          error, sizeof(error)) == 0);
    assert(flat_ffi_runtime_signature_add(&runtime, "s32(s32, s32)", &sig2,
                                          error, sizeof(error)) == 0);
    assert(sig1 != 0 && sig2 != 0 && sig1 != sig2);
    signature = flat_ffi_runtime_signature_get(&runtime, sig1);
    assert(signature != NULL);
    assert(flat_ffi_signature_arg_count(signature) == 2);

    /* Runtime callback handles own executable libffi closures independently
     * of the signature handle used to create them. */
    assert(flat_ffi_runtime_callback_add(&runtime, sig1, callback_add,
                                        &callback_calls, &callback_id,
                                        error, sizeof(error)) == 0);
    assert(callback_id != 0);
    callback_fn = (int (*)(int, int))flat_ffi_runtime_callback_code(&runtime, callback_id);
    assert(callback_fn != NULL);
    assert(callback_fn(19, 23) == 42);
    assert(callback_calls == 1);
    assert(flat_ffi_runtime_callback_code(&runtime, UINT64_C(999999)) == NULL);

    /* Closing a signature invalidates only its own ID; the callback copied
     * the ABI description and remains callable until its own close. */
    assert(flat_ffi_runtime_signature_close(&runtime, sig1) == 0);
    assert(callback_fn(20, 22) == 42);
    assert(callback_calls == 2);
    assert(flat_ffi_runtime_signature_get(&runtime, sig1) == NULL);
    assert(flat_ffi_runtime_signature_close(&runtime, sig1) != 0);
    assert(flat_ffi_runtime_signature_get(&runtime, sig2) != NULL);
    assert(flat_ffi_runtime_callback_close(&runtime, callback_id) == 0);
    assert(flat_ffi_runtime_callback_close(&runtime, callback_id) != 0);
    assert(flat_ffi_runtime_callback_code(&runtime, callback_id) == NULL);

    /* Invalid library/symbol/call handles fail cleanly and do not create state. */
    assert(flat_ffi_library_open(runtime.libraries, "./this-library-must-not-exist.so",
                                 &library, error, sizeof(error)) != 0);
    assert(library == 0);
    assert(flat_ffi_symbol_open(runtime.libraries, UINT64_C(999999), "missing",
                                &symbol, error, sizeof(error)) != 0);
    assert(symbol == 0);
    assert(flat_ffi_call_wait(runtime.calls, UINT64_C(999999), &result,
                              error, sizeof(error)) != 0);
    assert(flat_ffi_call_close(runtime.calls, UINT64_C(999999),
                               error, sizeof(error)) != 0);

    /* The independent second signature remains usable until explicitly closed. */
    assert(flat_ffi_runtime_signature_close(&runtime, sig2) == 0);
    assert(flat_ffi_runtime_signature_get(&runtime, sig2) == NULL);
    assert(flat_ffi_runtime_signature_close(&runtime, sig2) != 0);

    flat_ffi_runtime_destroy(&runtime);
    puts("ffi runtime errors and lifecycle: OK");
    return 0;
}
