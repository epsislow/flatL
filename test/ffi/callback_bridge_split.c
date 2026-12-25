#include "flat_ffi_callback_bridge.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

typedef struct Worker { FlatFfiCallbackBridge *bridge; int input; int output; } Worker;
static void *worker_main(void *arg) {
    Worker *w = (Worker *)arg;
    assert(flat_ffi_callback_bridge_invoke(w->bridge, &w->input, sizeof(w->input),
                                           &w->output, sizeof(w->output)) == 0);
    return NULL;
}
int main(void) {
    FlatFfiCallbackBridge *bridge = flat_ffi_callback_bridge_create();
    FlatFfiCallbackRequest *request = NULL;
    Worker w;
    pthread_t thread;
    const int *payload;
    size_t payload_size = 0;
    int intermediate, result;
    assert(bridge);
    w.bridge = bridge; w.input = 20; w.output = 0;
    assert(pthread_create(&thread, NULL, worker_main, &w) == 0);
    while (flat_ffi_callback_bridge_take(bridge, &request) == 0) { }
    assert(request);
    payload = (const int *)flat_ffi_callback_request_payload(request, &payload_size);
    assert(payload && payload_size == sizeof(int) && *payload == 20);
    /* Model a VM continuation spanning multiple scheduler quanta. */
    intermediate = *payload + 10;
    intermediate *= 2;
    result = intermediate + 1;
    assert(flat_ffi_callback_bridge_complete(bridge, request, 0,
                                              &result, sizeof(result)) == 0);
    assert(pthread_join(thread, NULL) == 0);
    assert(w.output == 61);
    flat_ffi_callback_bridge_destroy(bridge);
    puts("ffi callback split-phase take/complete: PASS");
    return 0;
}
