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
    fprintf(stderr, "runtime TCP resolver lifecycle failure at line %d\n", __LINE__); \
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
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0) return 0;
        pause_ms(5);
    }
    return -1;
}

static int test_cancel_while_queued(void) {
    FlatRuntime *rt = NULL;
    uint64_t clients[3] = {0}, sources[3] = {0};
    uint64_t errors[3] = {0}, closes[3] = {0};
    uint64_t listener = 0, listener_source = 0;
    uint16_t port = 0;
    int i, rc = -1;

    rt = flat_runtime_create(NULL);
    if (!rt) goto done;
    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 4, &listener,
            &listener_source, &port) != 0 || !port ||
        flat_runtime_tcp_stop(rt, listener) != 0) goto done;
    listener = 0;

    /* Keep both workers asleep so every connect remains in the resolver queue. */
    if (flat_runtime_tcp_test_resolver_pause(rt, 1) != 0) goto done;
    for (i = 0; i < 3; ++i) {
        if (flat_runtime_tcp_connect(rt, "localhost", port, 300000,
                &clients[i], &sources[i]) != 0 || !clients[i] || !sources[i] ||
            flat_runtime_event_subscribe(rt, sources[i], "socket", "error",
                &errors[i]) != 0 ||
            flat_runtime_event_subscribe(rt, sources[i], "socket", "close",
                &closes[i]) != 0) goto done;
    }

    /* A queued cancellation emits close immediately and suppresses the
     * eventual resolver result: no error and no second close are published. */
    if (flat_runtime_tcp_close(rt, clients[1]) != 0 ||
        wait_pending(rt, closes[1]) != 0) goto done;
    if (flat_runtime_tcp_test_resolver_pause(rt, 0) != 0) goto done;

    for (i = 0; i < 3; ++i) {
        if (i == 1) continue;
        if (wait_pending(rt, errors[i]) != 0 || wait_pending(rt, closes[i]) != 0)
            goto done;
        if (flat_runtime_event_pending(rt, errors[i]) != 1 ||
            flat_runtime_event_pending(rt, closes[i]) != 1) goto done;
    }

    /* Let workers drain the canceled job and verify no late terminal events. */
    pause_ms(200);
    if (flat_runtime_event_pending(rt, errors[1]) != 0 ||
        flat_runtime_event_pending(rt, closes[1]) != 1) goto done;
    for (i = 0; i < 3; ++i) {
        if (i == 1) continue;
        if (flat_runtime_event_pending(rt, errors[i]) != 1 ||
            flat_runtime_event_pending(rt, closes[i]) != 1) goto done;
    }
    rc = 0;

done:
    if (rt) (void)flat_runtime_destroy(rt);
    return rc;
}

static int test_destroy_with_queued_jobs(void) {
    FlatRuntime *rt = NULL;
    uint64_t clients[8] = {0}, sources[8] = {0};
    uint64_t listener = 0, listener_source = 0;
    uint16_t port = 0;
    int i, rc = -1;

    rt = flat_runtime_create(NULL);
    if (!rt) goto done;
    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 4, &listener,
            &listener_source, &port) != 0 || !port ||
        flat_runtime_tcp_stop(rt, listener) != 0) goto done;
    listener = 0;
    if (flat_runtime_tcp_test_resolver_pause(rt, 1) != 0) goto done;
    for (i = 0; i < 8; ++i) {
        if (flat_runtime_tcp_connect(rt, "localhost", port, 300000,
                &clients[i], &sources[i]) != 0 || !clients[i] || !sources[i])
            goto done;
    }

    /* Teardown wakes paused workers, joins them, and releases queued jobs and
     * resolving peers without waiting for DNS completion. */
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
    if (test_cancel_while_queued() != 0) {
        fprintf(stderr, "runtime TCP queued cancellation scenario failed\n");
        return 1;
    }
    if (test_destroy_with_queued_jobs() != 0) {
        fprintf(stderr, "runtime TCP queued teardown scenario failed\n");
        return 1;
    }
    printf("runtime-tcp-resolver-lifecycle-OK\n");
    return 0;
}
