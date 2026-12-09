#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_runtime_socket.h"
#include "flat_value.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PAYLOAD_SIZE (8 * 1024 * 1024)

typedef struct Sender {
    FlatRuntime *runtime;
    uint64_t socket_id;
    atomic_int started;
    atomic_int in_send;
    atomic_int successes;
    atomic_int failures;
} Sender;

static void *sender_main(void *opaque) {
    Sender *s = (Sender *)opaque;
    unsigned char *payload = (unsigned char *)malloc(PAYLOAD_SIZE);
    char error[128];
    if (!payload) {
        atomic_fetch_add(&s->failures, 1);
        atomic_store_explicit(&s->in_send, 1, memory_order_release);
        return NULL;
    }
    memset(payload, 0x5a, PAYLOAD_SIZE);
    atomic_store_explicit(&s->started, 1, memory_order_release);
    atomic_store_explicit(&s->in_send, 1, memory_order_release);
    {
        int rc = flat_runtime_ws_send(s->runtime, s->socket_id, 1,
                                      payload, PAYLOAD_SIZE, 500,
                                      error, sizeof error);
        if (rc == 0) atomic_fetch_add_explicit(&s->successes, 1, memory_order_relaxed);
        else atomic_fetch_add_explicit(&s->failures, 1, memory_order_relaxed);
    }
    atomic_store_explicit(&s->in_send, 0, memory_order_release);
    free(payload);
    return NULL;
}

static void pause_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatEventSubscriptionId sub = 0;
    uint64_t socket_id = 0;
    Sender sender;
    pthread_t thread;
    char url[256], error[256] = {0};
    const char *port = getenv("FLAT_TEST_WSS_PORT");
    FlatValue event;
    int thread_started = 0, rc = 1, pending;
    memset(&sender, 0, sizeof sender);
    memset(&event, 0, sizeof event);
    if (!port || !*port) { fprintf(stderr, "FLAT_TEST_WSS_PORT is required\n"); return 2; }
    runtime = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!runtime || !coll || !pool) goto done;
    snprintf(url, sizeof url, "wss://localhost:%s/send-cancel", port);
    if (flat_runtime_ws_connect(runtime, url, 5000, 1024 * 1024,
                                &socket_id, error, sizeof error) != 0 || !socket_id ||
        flat_runtime_event_subscribe(runtime, socket_id, "socket", "close", &sub) != 0) {
        fprintf(stderr, "WSS connect/subscribe failed: %s\n", error); goto done;
    }
    sender.runtime = runtime;
    sender.socket_id = socket_id;
    atomic_init(&sender.started, 0);
    atomic_init(&sender.in_send, 0);
    atomic_init(&sender.successes, 0);
    atomic_init(&sender.failures, 0);
    if (pthread_create(&thread, NULL, sender_main, &sender) != 0) {
        fprintf(stderr, "sender thread creation failed\n"); goto done;
    }
    thread_started = 1;
    while (!atomic_load_explicit(&sender.started, memory_order_acquire)) pause_ms(1);
    while (!atomic_load_explicit(&sender.in_send, memory_order_acquire)) pause_ms(1);
    /* Let the single large SEND enter the runtime/transport path before CANCEL competes. */
    pause_ms(2);
    if (!atomic_load_explicit(&sender.in_send, memory_order_acquire)) {
        fprintf(stderr, "SEND completed before CANCEL could overlap it\n");
        goto done;
    }
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0) {
        fprintf(stderr, "runtime CANCEL request failed\n"); goto done;
    }
    pthread_join(thread, NULL);
    thread_started = 0;
    if (flat_runtime_socket_count(runtime) != 0) {
        fprintf(stderr, "socket_count after concurrent CANCEL expected 0 got %zu\n",
                flat_runtime_socket_count(runtime)); goto done;
    }
    pending = flat_runtime_event_pending(runtime, sub);
    if (pending != 1 ||
        flat_runtime_event_next(runtime, sub, coll, pool, NULL, &event) != 1 ||
        event.tag != VAL_NULL) {
        fprintf(stderr, "terminal close event missing/invalid (pending=%d)\n", pending); goto done;
    }
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);
    if (flat_runtime_event_pending(runtime, sub) != 0) {
        fprintf(stderr, "duplicate terminal close event observed\n"); goto done;
    }
    if (flat_runtime_event_unsubscribe(runtime, sub) != 0) goto done;
    sub = 0;
    if (flat_runtime_destroy(runtime) != 0) {
        runtime = NULL; fprintf(stderr, "runtime destroy failed\n"); goto done;
    }
    runtime = NULL;
    printf("WSS_SEND_CANCEL_OK sends=%d failures=%d socket_count=0 close_events=1\n",
           atomic_load(&sender.successes), atomic_load(&sender.failures));
    rc = 0;
done:
    if (thread_started) pthread_join(thread, NULL);
    flat_value_release(coll, pool, &event);
    if (runtime) {
        if (sub) (void)flat_runtime_event_unsubscribe(runtime, sub);
        (void)flat_runtime_destroy(runtime);
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
