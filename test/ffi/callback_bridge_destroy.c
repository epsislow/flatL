#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_callback_bridge.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct State {
    FlatFfiCallbackBridge *bridge;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int handler_entered;
    int release_handler;
    int destroy_started;
    int destroy_done;
    int input;
    int output;
} State;

static int blocking_handler(void *user, const void *payload, size_t payload_size,
                            void *result, size_t result_size) {
    State *s = (State *)user;
    assert(payload_size == sizeof(int) && result_size == sizeof(int));
    pthread_mutex_lock(&s->mutex);
    s->handler_entered = 1;
    pthread_cond_broadcast(&s->cond);
    while (!s->release_handler) pthread_cond_wait(&s->cond, &s->mutex);
    pthread_mutex_unlock(&s->mutex);
    memcpy(result, payload, sizeof(int));
    return 0;
}

static void *invoke_main(void *arg) {
    State *s = (State *)arg;
    assert(flat_ffi_callback_bridge_invoke(s->bridge, &s->input, sizeof(int),
                                           &s->output, sizeof(int)) == 0);
    return NULL;
}

static void *pump_main(void *arg) {
    State *s = (State *)arg;
    int rc;
    do {
        rc = flat_ffi_callback_bridge_pump(s->bridge, blocking_handler, s);
        if (rc == 0) {
            struct timespec pause = {0, 1000000};
            nanosleep(&pause, NULL);
        }
    } while (rc == 0);
    assert(rc == 1);
    return NULL;
}

static void *destroy_main(void *arg) {
    State *s = (State *)arg;
    pthread_mutex_lock(&s->mutex);
    s->destroy_started = 1;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->mutex);
    flat_ffi_callback_bridge_destroy(s->bridge);
    pthread_mutex_lock(&s->mutex);
    s->destroy_done = 1;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->mutex);
    return NULL;
}

int main(void) {
    State s;
    pthread_t invoker, pump, destroyer;
    memset(&s, 0, sizeof(s));
    assert(pthread_mutex_init(&s.mutex, NULL) == 0);
    assert(pthread_cond_init(&s.cond, NULL) == 0);
    s.bridge = flat_ffi_callback_bridge_create();
    assert(s.bridge);
    s.input = 73;
    assert(pthread_create(&invoker, NULL, invoke_main, &s) == 0);
    assert(pthread_create(&pump, NULL, pump_main, &s) == 0);

    pthread_mutex_lock(&s.mutex);
    while (!s.handler_entered) pthread_cond_wait(&s.cond, &s.mutex);
    pthread_mutex_unlock(&s.mutex);

    assert(pthread_create(&destroyer, NULL, destroy_main, &s) == 0);
    pthread_mutex_lock(&s.mutex);
    while (!s.destroy_started) pthread_cond_wait(&s.cond, &s.mutex);
    assert(!s.destroy_done);
    s.release_handler = 1;
    pthread_cond_broadcast(&s.cond);
    pthread_mutex_unlock(&s.mutex);

    assert(pthread_join(invoker, NULL) == 0);
    assert(pthread_join(pump, NULL) == 0);
    assert(pthread_join(destroyer, NULL) == 0);
    assert(s.output == 73 && s.destroy_done);
    pthread_cond_destroy(&s.cond);
    pthread_mutex_destroy(&s.mutex);
    puts("ffi callback bridge destroy/pump race: PASS");
    return 0;
}
