#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include <stdio.h>
#include <stdint.h>

#define TEST_FAIL() do { \
    fprintf(stderr, "runtime TCP parallel active resolver failure at iteration %d line %d\n", iteration, __LINE__); \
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

static int wait_active_workers(FlatRuntime *rt, int expected) {
    int i;
    for (i = 0; i < 5000; ++i) {
        if (flat_runtime_tcp_test_resolver_active_count(rt) == expected) return 0;
        pause_ms(2);
    }
    return -1;
}

int main(void) {
    int iteration;
    for (iteration = 0; iteration < 12; ++iteration) {
        FlatRuntime *rt = NULL;
        uint64_t sockets[2] = {0, 0}, sources[2] = {0, 0};
        uint64_t errors = 0, closes = 0;
        int rc = -1;

        rt = flat_runtime_create(NULL);
        if (!rt) TEST_FAIL();
        if (flat_runtime_tcp_test_resolver_active_pause(rt, 1) != 0) TEST_FAIL();
        if (flat_runtime_tcp_connect(rt, "localhost", 9, 300000,
                &sockets[0], &sources[0]) != 0 || !sockets[0] || !sources[0] ||
            wait_active_workers(rt, 1) != 0) TEST_FAIL();
        if (flat_runtime_tcp_connect(rt, "localhost", 9, 300000,
                &sockets[1], &sources[1]) != 0 || !sockets[1] || !sources[1] ||
            /* Wake both test workers: the first is itself waiting on the same
             * condition variable at the active-job gate. */
            flat_runtime_tcp_test_resolver_active_pause(rt, 1) != 0 ||
            flat_runtime_event_subscribe(rt, sources[0], "socket", "error", &errors) != 0 ||
            flat_runtime_event_subscribe(rt, sources[0], "socket", "close", &closes) != 0 ||
            wait_active_workers(rt, 2) != 0) TEST_FAIL();

        /* Both resolver workers now own dequeued jobs and are held immediately
         * before getaddrinfo. Cancel one peer, then destroy the runtime while
         * the other worker and the canceled worker are still active. */
        if (flat_runtime_tcp_close(rt, sockets[0]) != 0) TEST_FAIL();
        for (int i = 0; i < 1000 && flat_runtime_event_pending(rt, closes) == 0; ++i)
            pause_ms(2);
        if (flat_runtime_event_pending(rt, closes) != 1 ||
            flat_runtime_event_pending(rt, errors) != 0) TEST_FAIL();
        if (flat_runtime_event_unsubscribe(rt, errors) != 0 ||
            flat_runtime_event_unsubscribe(rt, closes) != 0) TEST_FAIL();

        {
            int destroy_rc = flat_runtime_destroy(rt);
            rt = NULL;
            if (destroy_rc != 0) {
                fprintf(stderr, "runtime destroy returned %d at iteration %d\n", destroy_rc, iteration);
                goto done;
            }
        }
        rt = NULL;
        rc = 0;

done:
        if (rt) (void)flat_runtime_destroy(rt);
        if (rc != 0) return 1;
    }
    printf("runtime-tcp-parallel-active-resolver-OK\n");
    return 0;
}
