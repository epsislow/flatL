#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_runtime_socket.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CLIENTS 3
#define MIN_RECEIVE_EVENTS 2
#define WAIT_MS 5000

typedef struct ClientSubscriptions {
    uint64_t socket_id;
    FlatEventSubscriptionId receive_sub;
    FlatEventSubscriptionId close_sub;
} ClientSubscriptions;

static void pause_ms(long ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
}

static int wait_for_receive_fanout(FlatRuntime *runtime,
                                   ClientSubscriptions clients[CLIENTS]) {
    long elapsed;
    for (elapsed = 0; elapsed < WAIT_MS; ++elapsed) {
        int ready = 1;
        int i;
        for (i = 0; i < CLIENTS; ++i) {
            if (flat_runtime_event_pending(runtime, clients[i].receive_sub) < MIN_RECEIVE_EVENTS) {
                ready = 0;
                break;
            }
        }
        if (ready) return 0;
        pause_ms(1);
    }
    return -1;
}

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    ClientSubscriptions clients[CLIENTS];
    FlatValue event;
    char url[256], error[256] = {0};
    const char *port = getenv("FLAT_TEST_WSS_PORT");
    int i, rc = 1;
    size_t total_receive = 0;

    memset(clients, 0, sizeof clients);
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
        snprintf(url, sizeof url, "wss://localhost:%s/fanout/%d", port, i + 1);
        if (flat_runtime_ws_connect(runtime, url, 5000, 4096,
                                    &clients[i].socket_id, error, sizeof error) != 0 ||
            !clients[i].socket_id ||
            flat_runtime_event_subscribe(runtime, clients[i].socket_id, "socket", "receive",
                                         &clients[i].receive_sub) != 0 ||
            flat_runtime_event_subscribe(runtime, clients[i].socket_id, "socket", "close",
                                         &clients[i].close_sub) != 0) {
            fprintf(stderr, "WSS client %d connect/subscribe failed: %s\n", i + 1, error);
            goto done;
        }
    }
    if (flat_runtime_socket_count(runtime) != CLIENTS) {
        fprintf(stderr, "socket_count before CANCEL expected %d got %zu\n",
                CLIENTS, flat_runtime_socket_count(runtime));
        goto done;
    }

    /* Each independent reader must publish multiple RECEIVE events before the
     * runtime-wide CANCEL races the still-active server-side frame producers. */
    if (wait_for_receive_fanout(runtime, clients) != 0) {
        fprintf(stderr, "timed out waiting for RECEIVE events from all readers\n");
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
        int pending = flat_runtime_event_pending(runtime, clients[i].receive_sub);
        int close_pending = flat_runtime_event_pending(runtime, clients[i].close_sub);
        if (pending < MIN_RECEIVE_EVENTS || close_pending != 1) {
            fprintf(stderr, "client %d queues invalid after CANCEL: receive=%d close=%d\n",
                    i + 1, pending, close_pending);
            goto done;
        }
        while ((pending = flat_runtime_event_pending(runtime, clients[i].receive_sub)) > 0) {
            if (flat_runtime_event_next(runtime, clients[i].receive_sub, coll, pool,
                                        NULL, &event) != 1 || event.tag != VAL_OBJECT) {
                fprintf(stderr, "client %d has invalid RECEIVE event\n", i + 1);
                goto done;
            }
            flat_value_release(coll, pool, &event);
            memset(&event, 0, sizeof event);
            total_receive++;
        }
        if (flat_runtime_event_next(runtime, clients[i].close_sub, coll, pool,
                                    NULL, &event) != 1 || event.tag != VAL_NULL) {
            fprintf(stderr, "client %d terminal CLOSE event missing/invalid\n", i + 1);
            goto done;
        }
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
        if (flat_runtime_event_pending(runtime, clients[i].close_sub) != 0 ||
            flat_runtime_event_pending(runtime, clients[i].receive_sub) != 0) {
            fprintf(stderr, "client %d observed duplicate CLOSE or post-shutdown RECEIVE\n", i + 1);
            goto done;
        }
    }

    /* Stop has joined all readers. Their queues must remain stable after the
     * runtime is idle; a late publication would indicate a reader lifetime bug. */
    pause_ms(150);
    for (i = 0; i < CLIENTS; ++i) {
        if (flat_runtime_event_pending(runtime, clients[i].receive_sub) != 0 ||
            flat_runtime_event_pending(runtime, clients[i].close_sub) != 0) {
            fprintf(stderr, "client %d received a late event after reader join\n", i + 1);
            goto done;
        }
        if (flat_runtime_event_unsubscribe(runtime, clients[i].receive_sub) != 0 ||
            flat_runtime_event_unsubscribe(runtime, clients[i].close_sub) != 0) goto done;
        clients[i].receive_sub = clients[i].close_sub = 0;
    }
    if (flat_runtime_destroy(runtime) != 0) {
        runtime = NULL;
        fprintf(stderr, "runtime destroy after reader CANCEL failed\n");
        goto done;
    }
    runtime = NULL;
    printf("WSS_READER_CANCEL_OK clients=%d receive_events=%zu socket_count=0 close_events=%d late_events=0\n",
           CLIENTS, total_receive, CLIENTS);
    rc = 0;

done:
    flat_value_release(coll, pool, &event);
    if (runtime) {
        for (i = 0; i < CLIENTS; ++i) {
            if (clients[i].receive_sub) (void)flat_runtime_event_unsubscribe(runtime, clients[i].receive_sub);
            if (clients[i].close_sub) (void)flat_runtime_event_unsubscribe(runtime, clients[i].close_sub);
        }
        (void)flat_runtime_destroy(runtime);
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
