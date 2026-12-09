#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_runtime_socket.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLIENTS 3

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatEventSubscriptionId subscriptions[CLIENTS] = {0};
    uint64_t sockets[CLIENTS] = {0};
    char url[256], error[256] = {0};
    const char *port = getenv("FLAT_TEST_WSS_PORT");
    FlatValue event;
    int i, rc = 1;

    memset(&event, 0, sizeof event);
    if (!port || !*port) {
        fprintf(stderr, "FLAT_TEST_WSS_PORT is required\n");
        return 2;
    }
    runtime = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!runtime || !coll || !pool) goto done;

    for (i = 0; i < CLIENTS; ++i) {
        snprintf(url, sizeof url, "wss://localhost:%s/cancel/%d", port, i + 1);
        if (flat_runtime_ws_connect(runtime, url, 5000, 1024, &sockets[i],
                                    error, sizeof error) != 0 ||
            sockets[i] == 0 ||
            flat_runtime_event_subscribe(runtime, sockets[i], "socket", "close",
                                         &subscriptions[i]) != 0) {
            fprintf(stderr, "WSS client %d connect/subscribe failed: %s\n", i, error);
            goto done;
        }
    }
    if (flat_runtime_socket_count(runtime) != CLIENTS) {
        fprintf(stderr, "socket_count before CANCEL expected %d got %zu\n",
                CLIENTS, flat_runtime_socket_count(runtime));
        goto done;
    }

    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0) {
        fprintf(stderr, "runtime CANCEL request failed\n");
        goto done;
    }
    if (flat_runtime_socket_count(runtime) != 0) {
        fprintf(stderr, "socket_count after CANCEL expected 0 got %zu\n",
                flat_runtime_socket_count(runtime));
        goto done;
    }

    for (i = 0; i < CLIENTS; ++i) {
        int pending = flat_runtime_event_pending(runtime, subscriptions[i]);
        if (pending != 1 ||
            flat_runtime_event_next(runtime, subscriptions[i], coll, pool, NULL, &event) != 1 ||
            event.tag != VAL_NULL) {
            fprintf(stderr, "client %d terminal close event missing/invalid (pending=%d)\n",
                    i, pending);
            goto done;
        }
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
        if (flat_runtime_event_unsubscribe(runtime, subscriptions[i]) != 0) goto done;
        subscriptions[i] = 0;
    }
    if (flat_runtime_destroy(runtime) != 0) {
        runtime = NULL;
        fprintf(stderr, "runtime destroy after CANCEL failed\n");
        goto done;
    }
    runtime = NULL;
    puts("WSS_CANCEL_CLEANUP_OK clients=3 socket_count=0 close_events=3");
    rc = 0;

done:
    flat_value_release(coll, pool, &event);
    if (runtime) {
        for (i = 0; i < CLIENTS; ++i)
            if (subscriptions[i]) (void)flat_runtime_event_unsubscribe(runtime, subscriptions[i]);
        (void)flat_runtime_destroy(runtime);
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
