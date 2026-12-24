#include "flat_ffi_callback.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct DispatchState { int calls; int value; } DispatchState;
extern int flat_ffi_fixture_apply(int (*callback)(int, int), int left, int right);
extern double flat_ffi_fixture_apply_double(double (*callback)(double, double), double left, double right);
extern void flat_ffi_fixture_notify(void (*callback)(int), int value);
static int add_dispatch(void *user, void *result, void **arguments) {
    DispatchState *state = (DispatchState *)user;
    int left = *(int *)arguments[0];
    int right = *(int *)arguments[1];
    *(int *)result = left + right;
    state->calls++;
    state->value = left + right;
    return 0;
}
static int double_dispatch(void *user, void *result, void **arguments) {
    (void)user;
    *(double *)result = *(double *)arguments[0] * *(double *)arguments[1];
    return 0;
}
static int notify_dispatch(void *user, void *result, void **arguments) {
    DispatchState *state = (DispatchState *)user;
    (void)result;
    state->calls++;
    state->value = *(int *)arguments[0];
    return 0;
}

int main(void) {
    FlatFfiSignature *signature = NULL;
    FlatFfiCallback *callback = NULL;
    DispatchState state = {0, 0};
    char error[160] = {0};
    int (*apply)(int (*)(int, int), int, int);
    double (*apply_double)(double (*)(double, double), double, double);
    void (*notify)(void (*)(int), int);

    assert(flat_ffi_signature_parse("s32(s32,s32)", &signature, error, sizeof(error)) == 0);
    assert(flat_ffi_callback_create(signature, add_dispatch, &state, &callback, error, sizeof(error)) == 0);
    apply = (int (*)(int (*)(int, int), int, int))flat_ffi_fixture_apply;
    assert(apply((int (*)(int, int))flat_ffi_callback_code(callback), 19, 23) == 42);
    assert(state.calls == 1 && state.value == 42);
    flat_ffi_callback_destroy(callback);
    callback = NULL;
    flat_ffi_signature_destroy(signature);
    signature = NULL;

    assert(flat_ffi_signature_parse("f64(f64,f64)", &signature, error, sizeof(error)) == 0);
    assert(flat_ffi_callback_create(signature, double_dispatch, NULL, &callback, error, sizeof(error)) == 0);
    apply_double = (double (*)(double (*)(double, double), double, double))flat_ffi_fixture_apply_double;
    assert(fabs(apply_double((double (*)(double, double))flat_ffi_callback_code(callback), 6.0, 7.0) - 42.0) < 1e-9);
    flat_ffi_callback_destroy(callback);
    callback = NULL;
    flat_ffi_signature_destroy(signature);
    signature = NULL;

    assert(flat_ffi_signature_parse("void(s32)", &signature, error, sizeof(error)) == 0);
    assert(flat_ffi_callback_create(signature, notify_dispatch, &state, &callback, error, sizeof(error)) == 0);
    notify = (void (*)(void (*)(int), int))flat_ffi_fixture_notify;
    notify((void (*)(int))flat_ffi_callback_code(callback), 77);
    assert(state.calls == 2 && state.value == 77);
    flat_ffi_callback_destroy(callback);
    flat_ffi_signature_destroy(signature);
    puts("ffi callback trampoline ABI: PASS");
    return 0;
}
