#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include "flat_number.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define QUEUE_LIMIT 32
#define TEST_FAIL() do { \
    fprintf(stderr, "runtime TCP resolver queue failure at line %d\n", __LINE__); \
    goto done; \
} while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

static int wait_pending(FlatRuntime *rt, uint64_t sub) {
    int i;
    for (i = 0; i < 4000; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0) return 0;
        pause_ms(5);
    }
    return -1;
}

int main(void) {
    FlatRuntime *rt = NULL;
    uint64_t clients[QUEUE_LIMIT] = {0};
    uint64_t sources[QUEUE_LIMIT] = {0};
    uint64_t error_subs[QUEUE_LIMIT] = {0};
    uint64_t close_subs[QUEUE_LIMIT] = {0};
    uint64_t rejected_client = UINT64_MAX, rejected_source = UINT64_MAX;
    uint64_t listener = 0, listener_source = 0;
    uint16_t port = 0;
    int i, rc = 1;

    rt = flat_runtime_create(NULL);
    if (!rt) TEST_FAIL();

    /* Reserve and release a loopback port so every resolved connect is refused. */
    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 4, &listener,
                                &listener_source, &port) != 0 || !port ||
        flat_runtime_tcp_stop(rt, listener) != 0)
        TEST_FAIL();
    listener = 0;

    /* Hold both resolver workers before adding jobs, making the 32-entry
     * queued-job boundary deterministic instead of timing-dependent. */
    if (flat_runtime_tcp_test_resolver_pause(rt, 1) != 0) TEST_FAIL();
    for (i = 0; i < QUEUE_LIMIT; ++i) {
        if (flat_runtime_tcp_connect(rt, "localhost", port, 300000,
                                    &clients[i], &sources[i]) != 0 ||
            !clients[i] || !sources[i] ||
            flat_runtime_event_subscribe(rt, sources[i], "socket", "error",
                                         &error_subs[i]) != 0 ||
            flat_runtime_event_subscribe(rt, sources[i], "socket", "close",
                                         &close_subs[i]) != 0)
            TEST_FAIL();
    }

    /* The 33rd waiting job must be rejected, with output IDs left cleared. */
    if (flat_runtime_tcp_connect(rt, "localhost", port, 300000,
                                 &rejected_client, &rejected_source) == 0 ||
        rejected_client != 0 || rejected_source != 0)
        TEST_FAIL();

    if (flat_runtime_tcp_test_resolver_pause(rt, 0) != 0) TEST_FAIL();
    for (i = 0; i < QUEUE_LIMIT; ++i) {
        if (wait_pending(rt, error_subs[i]) != 0 ||
            wait_pending(rt, close_subs[i]) != 0)
            TEST_FAIL();
    }

    /* Every admitted job must terminate exactly once with error then close. */
    {
        FlatCollectionPool *coll = flat_coll_create();
        FlatStringPool *pool = flat_pool_create();
        FlatValue event;
        memset(&event, 0, sizeof event);
        if (!coll || !pool) {
            if (coll) flat_coll_destroy(coll);
            if (pool) flat_pool_destroy(pool);
            TEST_FAIL();
        }
        for (i = 0; i < QUEUE_LIMIT; ++i) {
            if (flat_runtime_event_next(rt, error_subs[i], coll, pool, NULL, &event) != 1 ||
                event.tag != VAL_OBJECT) {
                flat_value_release(coll, pool, &event);
                flat_coll_destroy(coll); flat_pool_destroy(pool);
                TEST_FAIL();
            }
            flat_value_release(coll, pool, &event);
            memset(&event, 0, sizeof event);
            if (flat_runtime_event_next(rt, close_subs[i], coll, pool, NULL, &event) != 1 ||
                event.tag != VAL_NULL) {
                flat_value_release(coll, pool, &event);
                flat_coll_destroy(coll); flat_pool_destroy(pool);
                TEST_FAIL();
            }
            flat_value_release(coll, pool, &event);
            memset(&event, 0, sizeof event);
            if (flat_runtime_event_pending(rt, error_subs[i]) != 0 ||
                flat_runtime_event_pending(rt, close_subs[i]) != 0) {
                flat_coll_destroy(coll); flat_pool_destroy(pool);
                TEST_FAIL();
            }
        }
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    rc = 0;

done:
    if (rt) (void)flat_runtime_destroy(rt);
    if (rc) fprintf(stderr, "runtime TCP resolver queue test failed\n");
    else printf("runtime-tcp-resolver-queue-OK\n");
    return rc;
}
