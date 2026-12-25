#include "flat_ffi_callback.h"
#include <ffi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <pthread.h>

struct FlatFfiCallback {
    ffi_cif cif;
    ffi_type **argument_types;
    ffi_closure *closure;
    void *code;
    size_t argument_count;
    FlatFfiType result_type;
    FlatFfiCallbackDispatch dispatch;
    void *user;
    pthread_mutex_t lifecycle_mutex;
    pthread_cond_t lifecycle_idle;
    size_t active_dispatches;
    int closing;
};

static void callback_error(char *error, size_t capacity, const char *message) {
    if (error && capacity) snprintf(error, capacity, "%s", message);
}

static ffi_type *callback_ffi_type(FlatFfiType type) {
    switch (type) {
        case FLAT_FFI_TYPE_VOID: return &ffi_type_void;
        case FLAT_FFI_TYPE_BOOL: return &ffi_type_uint8;
        case FLAT_FFI_TYPE_S16: return &ffi_type_sint16;
        case FLAT_FFI_TYPE_U16: return &ffi_type_uint16;
        case FLAT_FFI_TYPE_S32: return &ffi_type_sint32;
        case FLAT_FFI_TYPE_U32: return &ffi_type_uint32;
        case FLAT_FFI_TYPE_S64: return &ffi_type_sint64;
        case FLAT_FFI_TYPE_U64: return &ffi_type_uint64;
        case FLAT_FFI_TYPE_SX: return sizeof(intptr_t) == 8 ? &ffi_type_sint64 : &ffi_type_sint32;
        case FLAT_FFI_TYPE_UX: return sizeof(uintptr_t) == 8 ? &ffi_type_uint64 : &ffi_type_uint32;
        case FLAT_FFI_TYPE_F32: return &ffi_type_float;
        case FLAT_FFI_TYPE_F64: return &ffi_type_double;
        case FLAT_FFI_TYPE_PTR: case FLAT_FFI_TYPE_STR: case FLAT_FFI_TYPE_CSTR: return &ffi_type_pointer;
        default: return NULL;
    }
}

static void callback_entry(ffi_cif *cif, void *result, void **arguments, void *user_data) {
    FlatFfiCallback *callback = (FlatFfiCallback *)user_data;
    int dispatch_status = -1;
    (void)cif;
    if (result && callback->result_type != FLAT_FFI_TYPE_VOID)
        memset(result, 0, flat_ffi_type_size(callback->result_type));

    /* The embedding must stop admitting new native calls before destroy.
     * This gate drains callbacks that have entered the dispatcher already. */
    pthread_mutex_lock(&callback->lifecycle_mutex);
    if (callback->closing) {
        pthread_mutex_unlock(&callback->lifecycle_mutex);
        return;
    }
    callback->active_dispatches++;
    pthread_mutex_unlock(&callback->lifecycle_mutex);

    if (callback->dispatch)
        dispatch_status = callback->dispatch(callback->user, result, arguments);
    if (dispatch_status != 0 && result && callback->result_type != FLAT_FFI_TYPE_VOID) {
        /* Errors are reported through dispatcher-owned state. Never unwind
         * through a native C ABI frame. */
        memset(result, 0, flat_ffi_type_size(callback->result_type));
    }

    pthread_mutex_lock(&callback->lifecycle_mutex);
    if (callback->active_dispatches)
        callback->active_dispatches--;
    if (callback->active_dispatches == 0)
        pthread_cond_broadcast(&callback->lifecycle_idle);
    pthread_mutex_unlock(&callback->lifecycle_mutex);
}

int flat_ffi_callback_create(const FlatFfiSignature *signature,
                             FlatFfiCallbackDispatch dispatch, void *user,
                             FlatFfiCallback **out, char *error, size_t error_capacity) {
    FlatFfiCallback *callback;
    size_t i;
    ffi_status status;
    if (out) *out = NULL;
    if (!signature || !dispatch || !out) {
        callback_error(error, error_capacity, "ffi.callback.invalid-argument");
        return -1;
    }
    callback = (FlatFfiCallback *)calloc(1, sizeof(*callback));
    if (!callback) {
        callback_error(error, error_capacity, "ffi.out-of-memory");
        return -1;
    }
    if (pthread_mutex_init(&callback->lifecycle_mutex, NULL) != 0) {
        callback_error(error, error_capacity, "ffi.callback.lifecycle-init-failed");
        free(callback);
        return -1;
    }
    if (pthread_cond_init(&callback->lifecycle_idle, NULL) != 0) {
        callback_error(error, error_capacity, "ffi.callback.lifecycle-init-failed");
        pthread_mutex_destroy(&callback->lifecycle_mutex);
        free(callback);
        return -1;
    }
    callback->argument_count = flat_ffi_signature_arg_count(signature);
    callback->result_type = flat_ffi_signature_result(signature);
    callback->dispatch = dispatch;
    callback->user = user;
    if (callback->argument_count > UINT_MAX) {
        callback_error(error, error_capacity, "ffi.callback.too-many-arguments");
        goto fail;
    }
    if (callback->argument_count) {
        callback->argument_types = (ffi_type **)calloc(callback->argument_count, sizeof(*callback->argument_types));
        if (!callback->argument_types) {
            callback_error(error, error_capacity, "ffi.out-of-memory");
            goto fail;
        }
    }
    for (i = 0; i < callback->argument_count; ++i) {
        FlatFfiType type;
        if (flat_ffi_signature_arg(signature, i, &type) != 0 ||
            !(callback->argument_types[i] = callback_ffi_type(type))) {
            callback_error(error, error_capacity, "ffi.callback.unsupported-argument-type");
            goto fail;
        }
    }
    if (!callback_ffi_type(callback->result_type)) {
        callback_error(error, error_capacity, "ffi.callback.unsupported-result-type");
        goto fail;
    }
    status = ffi_prep_cif(&callback->cif, FFI_DEFAULT_ABI,
                          (unsigned)callback->argument_count,
                          callback_ffi_type(callback->result_type), callback->argument_types);
    if (status != FFI_OK) {
        callback_error(error, error_capacity, "ffi.callback.signature-not-supported-by-platform-abi");
        goto fail;
    }
    callback->closure = (ffi_closure *)ffi_closure_alloc(sizeof(ffi_closure), &callback->code);
    if (!callback->closure) {
        callback_error(error, error_capacity, "ffi.callback.closure-allocation-failed");
        goto fail;
    }
    status = ffi_prep_closure_loc(callback->closure, &callback->cif, callback_entry,
                                  callback, callback->code);
    if (status != FFI_OK) {
        callback_error(error, error_capacity, "ffi.callback.closure-preparation-failed");
        goto fail;
    }
    *out = callback;
    return 0;
fail:
    flat_ffi_callback_destroy(callback);
    return -1;
}

void *flat_ffi_callback_code(FlatFfiCallback *callback) {
    return callback ? callback->code : NULL;
}

int flat_ffi_callback_retire(FlatFfiCallback *callback) {
    if (!callback) return -1;
    pthread_mutex_lock(&callback->lifecycle_mutex);
    callback->closing = 1;
    while (callback->active_dispatches != 0)
        pthread_cond_wait(&callback->lifecycle_idle, &callback->lifecycle_mutex);
    pthread_mutex_unlock(&callback->lifecycle_mutex);
    return 0;
}

void flat_ffi_callback_destroy(FlatFfiCallback *callback) {
    if (!callback) return;
    /* The embedding must first stop/join every producer that can still call
       callback->code. Retire alone is safe while producers remain active;
       destroy is the final reclamation step after producer quiescence. */
    (void)flat_ffi_callback_retire(callback);
    if (callback->closure) ffi_closure_free(callback->closure);
    free(callback->argument_types);
    pthread_cond_destroy(&callback->lifecycle_idle);
    pthread_mutex_destroy(&callback->lifecycle_mutex);
    free(callback);
}
