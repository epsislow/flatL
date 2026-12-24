#include "flat_ffi_callback_bridge.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

typedef struct Worker { FlatFfiCallbackBridge *bridge; int input; int output; } Worker;
static int vm_handler(void *user, const void *payload, size_t payload_size,
                      void *result, size_t result_size) {
    int value;
    (void)user;
    assert(payload_size == sizeof(value) && result_size == sizeof(value));
    memcpy(&value, payload, sizeof(value));
    value = value * 2 + 1;
    memcpy(result, &value, sizeof(value));
    return 0;
}
static void *worker_main(void *arg) {
    Worker *w = (Worker *)arg;
    assert(flat_ffi_callback_bridge_invoke(w->bridge, &w->input, sizeof(w->input),
                                           &w->output, sizeof(w->output)) == 0);
    return NULL;
}
int main(void) {
    FlatFfiCallbackBridge *bridge = flat_ffi_callback_bridge_create();
    Worker w;
    pthread_t thread;
    assert(bridge);
    w.bridge = bridge; w.input = 20; w.output = 0;
    assert(pthread_create(&thread, NULL, worker_main, &w) == 0);
    while (flat_ffi_callback_bridge_pump(bridge, vm_handler, NULL) == 0) { }
    assert(pthread_join(thread, NULL) == 0);
    assert(w.output == 41);
    flat_ffi_callback_bridge_destroy(bridge);
    puts("ffi callback VM rendezvous bridge: PASS");
    return 0;
}
