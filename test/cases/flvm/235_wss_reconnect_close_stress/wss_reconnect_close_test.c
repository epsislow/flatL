#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CYCLES 20
#define WAIT_MS 5000
static void pause_ms(long ms) { struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L}; (void)nanosleep(&ts, NULL); }
int main(void) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    uint64_t previous_id = 0;
    char url[256], error[256] = {0};
    const char *port = getenv("FLAT_TEST_WSS_PORT");
    int i, rc = 1;
    size_t peer_closes = 0, local_closes = 0;
    if (!runtime || !coll || !pool || !port || !*port) goto done;
    for (i = 0; i < CYCLES; ++i) {
        uint64_t id = 0;
        FlatEventSubscriptionId close_sub = 0;
        FlatValue event;
        int pending = 0, elapsed;
        memset(&event, 0, sizeof event);
        snprintf(url, sizeof url, "wss://localhost:%s/reconnect/%d", port, i);
        if (flat_runtime_ws_connect(runtime, url, 5000, 4096, &id, error, sizeof error) != 0 || !id) {
            fprintf(stderr, "cycle %d connect failed: %s\n", i, error); goto done;
        }
        if (id <= previous_id || flat_runtime_socket_count(runtime) != 1 ||
            flat_runtime_event_subscribe(runtime, id, "socket", "close", &close_sub) != 0) {
            fprintf(stderr, "cycle %d invalid id/registry/subscription\n", i); goto done;
        }
        previous_id = id;
        if ((i & 1) == 0) {
            /* Local close: stop must join the reader and publish one terminal event. */
            if (flat_runtime_ws_close(runtime, id) != 0) {
                fprintf(stderr, "cycle %d local wsClose failed\n", i); goto done;
            }
            local_closes++;
        } else {
            /* Peer sends CLOSE; wait for reader publication, then remove registry entry. */
            for (elapsed = 0; elapsed < WAIT_MS; ++elapsed) {
                pending = flat_runtime_event_pending(runtime, close_sub);
                if (pending > 0) break;
                pause_ms(1);
            }
            if (pending != 1) {
                fprintf(stderr, "cycle %d peer CLOSE event timeout/duplicate: %d\n", i, pending); goto done;
            }
            if (flat_runtime_socket_count(runtime) != 1 || flat_runtime_ws_close(runtime, id) != 0) {
                fprintf(stderr, "cycle %d peer-close registry cleanup failed\n", i); goto done;
            }
            peer_closes++;
        }
        if (flat_runtime_socket_count(runtime) != 0) {
            fprintf(stderr, "cycle %d socket_count did not return to zero\n", i); goto done;
        }
        pending = flat_runtime_event_pending(runtime, close_sub);
        if (pending != 1 || flat_runtime_event_next(runtime, close_sub, coll, pool, NULL, &event) != 1 || event.tag != VAL_NULL) {
            fprintf(stderr, "cycle %d expected exactly one terminal CLOSE, pending=%d\n", i, pending); goto done;
        }
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
        if (flat_runtime_event_pending(runtime, close_sub) != 0 ||
            flat_runtime_event_unsubscribe(runtime, close_sub) != 0) {
            fprintf(stderr, "cycle %d duplicate CLOSE or unsubscribe failed\n", i); goto done;
        }
        pause_ms(5);
        if (flat_runtime_socket_count(runtime) != 0) {
            fprintf(stderr, "cycle %d registry changed after close\n", i); goto done;
        }
    }
    if (flat_runtime_destroy(runtime) != 0) { runtime = NULL; fprintf(stderr, "runtime destroy failed\n"); goto done; }
    runtime = NULL;
    printf("WSS_RECONNECT_CLOSE_OK cycles=%d local=%zu peer=%zu socket_count=0 duplicate_close=0\n", CYCLES, local_closes, peer_closes);
    rc = 0;
done:
    if (runtime) (void)flat_runtime_destroy(runtime);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
