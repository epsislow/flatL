#include "flat_ffi_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>

static int callback_add(void *user, void *result, void **arguments) {
    int *calls = (int *)user;
    *(int *)result = *(int *)arguments[0] + *(int *)arguments[1];
    (*calls)++;
    return 0;
}


typedef struct BlockingCallbackState {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int entered;
    int release_dispatch;
    int close_started;
    int close_done;
    FlatFfiRuntime *runtime;
    uint64_t callback_id;
    int close_status;
} BlockingCallbackState;

static int callback_blocking_add(void *user, void *result, void **arguments) {
    BlockingCallbackState *state = (BlockingCallbackState *)user;
    int value = *(int *)arguments[0] + *(int *)arguments[1];
    pthread_mutex_lock(&state->mutex);
    state->entered = 1;
    pthread_cond_broadcast(&state->cond);
    while (!state->release_dispatch)
        pthread_cond_wait(&state->cond, &state->mutex);
    pthread_mutex_unlock(&state->mutex);
    *(int *)result = value;
    return 0;
}

typedef int (*CallbackFn)(int, int);

static void *callback_worker(void *user) {
    CallbackFn fn = *(CallbackFn *)user;
    assert(fn(17, 25) == 42);
    return NULL;
}

static void *callback_close_worker(void *user) {
    BlockingCallbackState *state = (BlockingCallbackState *)user;
    pthread_mutex_lock(&state->mutex);
    state->close_started = 1;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
    state->close_status = flat_ffi_runtime_callback_close(state->runtime,
                                                           state->callback_id);
    pthread_mutex_lock(&state->mutex);
    state->close_done = 1;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->mutex);
    return NULL;
}

static void test_callback_close_waits_for_active_dispatch(FlatFfiRuntime *runtime,
                                                           uint64_t signature_id) {
    BlockingCallbackState state;
    pthread_t caller, closer;
    uint64_t callback_id = 0;
    char error[128] = {0};
    CallbackFn fn;
    struct timespec deadline;
    int wait_status = 0;

    memset(&state, 0, sizeof(state));
    assert(pthread_mutex_init(&state.mutex, NULL) == 0);
    assert(pthread_cond_init(&state.cond, NULL) == 0);
    state.runtime = runtime;
    assert(flat_ffi_runtime_callback_add(runtime, signature_id,
                                         callback_blocking_add, &state,
                                         &callback_id, error, sizeof(error)) == 0);
    state.callback_id = callback_id;
    fn = (int (*)(int, int))flat_ffi_runtime_callback_code(runtime, callback_id);
    assert(fn != NULL);
    assert(pthread_create(&caller, NULL, callback_worker, &fn) == 0);

    pthread_mutex_lock(&state.mutex);
    while (!state.entered)
        pthread_cond_wait(&state.cond, &state.mutex);
    pthread_mutex_unlock(&state.mutex);

    assert(pthread_create(&closer, NULL, callback_close_worker, &state) == 0);
    pthread_mutex_lock(&state.mutex);
    while (!state.close_started)
        pthread_cond_wait(&state.cond, &state.mutex);
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 100 * 1000 * 1000;
    if (deadline.tv_nsec >= 1000 * 1000 * 1000) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000 * 1000 * 1000;
    }
    while (!state.close_done && wait_status == 0)
        wait_status = pthread_cond_timedwait(&state.cond, &state.mutex, &deadline);
    assert(wait_status == ETIMEDOUT);
    assert(!state.close_done);
    state.release_dispatch = 1;
    pthread_cond_broadcast(&state.cond);
    pthread_mutex_unlock(&state.mutex);

    assert(pthread_join(caller, NULL) == 0);
    assert(pthread_join(closer, NULL) == 0);
    assert(state.close_status == 0);
    assert(state.close_done);
    assert(flat_ffi_runtime_callback_code(runtime, callback_id) == NULL);
    pthread_cond_destroy(&state.cond);
    pthread_mutex_destroy(&state.mutex);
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
    test_callback_close_waits_for_active_dispatch(&runtime, sig2);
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
