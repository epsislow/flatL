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
#include <stdio.h>
#include <stdint.h>

#define TEST_FAIL() do { \
    fprintf(stderr, "runtime TCP active resolver failure at line %d\n", __LINE__); \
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

static int wait_active(FlatRuntime *rt) {
    int i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_tcp_test_resolver_active_count(rt) > 0) return 0;
        pause_ms(2);
    }
    return -1;
}

static int test_close_while_worker_owns_job(void) {
    FlatRuntime *rt = NULL;
    uint64_t socket_id = 0, source_id = 0, errors = 0, closes = 0;
    int rc = -1;

    rt = flat_runtime_create(NULL);
    if (!rt) goto done;
    if (flat_runtime_tcp_test_resolver_active_pause(rt, 1) != 0 ||
        flat_runtime_tcp_connect(rt, "localhost", 9, 300000,
                                 &socket_id, &source_id) != 0 ||
        !socket_id || !source_id ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "error", &errors) != 0 ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "close", &closes) != 0 ||
        wait_active(rt) != 0) TEST_FAIL();

    /* The worker has dequeued and owns the job, but is held immediately before
     * getaddrinfo. Closing the peer must win over the eventual DNS result. */
    if (flat_runtime_tcp_close(rt, socket_id) != 0) TEST_FAIL();
    for (int i = 0; i < 1000 && flat_runtime_event_pending(rt, closes) == 0; ++i)
        pause_ms(2);
    if (flat_runtime_event_pending(rt, closes) != 1 ||
        flat_runtime_event_pending(rt, errors) != 0) TEST_FAIL();
    if (flat_runtime_tcp_test_resolver_active_pause(rt, 0) != 0) TEST_FAIL();
    for (int i = 0; i < 1000 && flat_runtime_tcp_test_resolver_active_count(rt) != 0; ++i)
        pause_ms(2);
    pause_ms(50);
    if (flat_runtime_tcp_test_resolver_active_count(rt) != 0 ||
        flat_runtime_event_pending(rt, errors) != 0 ||
        flat_runtime_event_pending(rt, closes) != 1) TEST_FAIL();
    rc = 0;

done:
    if (rt) (void)flat_runtime_destroy(rt);
    return rc;
}

static int test_destroy_while_worker_owns_job(void) {
    FlatRuntime *rt = NULL;
    uint64_t socket_id = 0, source_id = 0;
    int rc = -1;

    rt = flat_runtime_create(NULL);
    if (!rt) goto done;
    if (flat_runtime_tcp_test_resolver_active_pause(rt, 1) != 0 ||
        flat_runtime_tcp_connect(rt, "localhost", 9, 300000,
                                 &socket_id, &source_id) != 0 ||
        !socket_id || !source_id || wait_active(rt) != 0) TEST_FAIL();

    /* Teardown must wake the worker, let it release its dequeued job, and join
     * it before destroying the resolver synchronization primitives. */
    if (flat_runtime_destroy(rt) != 0) {
        rt = NULL;
        goto done;
    }
    rt = NULL;
    rc = 0;

done:
    if (rt) (void)flat_runtime_destroy(rt);
    return rc;
}

int main(void) {
    if (test_close_while_worker_owns_job() != 0) {
        fprintf(stderr, "runtime TCP active cancellation scenario failed\n");
        return 1;
    }
    if (test_destroy_while_worker_owns_job() != 0) {
        fprintf(stderr, "runtime TCP active teardown scenario failed\n");
        return 1;
    }
    printf("runtime-tcp-active-resolver-OK\n");
    return 0;
}
