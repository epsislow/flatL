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
#include "flat_tcp_transport.h"
#include "flat_number.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
static int wait_pending(FlatRuntime *rt, uint64_t sub) {
    int i;
    for (i = 0; i < 400; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0) return 0;
        pause_ms(5);
    }
    return -1;
}
static int get_number(FlatCollectionPool *coll, const FlatValue *obj,
                      const char *key, uint64_t *out) {
    FlatValue v;
    if (!obj || obj->tag != VAL_OBJECT || flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 ||
        v.tag != VAL_NUMBER) return -1;
    *out = (uint64_t)flat_number_as_f64(&v); return 0;
}
static int read_exact(FlatTcpDescriptor fd, void *data, size_t length) {
    unsigned char *p = (unsigned char *)data;
    size_t done = 0;
    for (;;) {
        long n = flat_tcp_socket_read(fd, p + done, length - done);
        if (n == FLAT_TCP_IO_WOULD_BLOCK) { pause_ms(2); continue; }
        if (n <= 0) return -1;
        done += (size_t)n;
        if (done == length) return 0;
    }
}
int main(void) {
    FlatRuntime *rt = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event, value;
    uint64_t listener = 0, listener_source = 0, listener_sub = 0;
    uint64_t client = 0, client_source = 0, open_sub = 0, accepted = 0, accepted_source = 0;
    uint64_t cancelled_client = 0, cancelled_source = 0;
    uint64_t timeout_client = 0, timeout_source = 0, timeout_error_sub = 0, timeout_close_sub = 0;
    uint64_t fallback_listener = 0, fallback_listener_source = 0, fallback_listener_sub = 0;
    uint64_t fallback_reserve_listener = 0, fallback_client = 0, fallback_source = 0;
    uint64_t fallback_open_sub = 0, fallback_accepted = 0, fallback_accepted_source = 0;
    uint16_t port = 0, fallback_port = 0, rejected_port = 0;
    int rc = 1;
    unsigned char payload[] = {'C', 0, 'L', 0xff};
    unsigned char received[sizeof payload];
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    if (!rt || !coll || !pool) goto done;
    if (flat_runtime_tcp_listen(rt, "::1", 0, 16, &listener,
                                &listener_source, &port) != 0 || !port ||
        flat_runtime_event_subscribe(rt, listener_source, "socket", "connection", &listener_sub) != 0)
        goto done;
    if (flat_runtime_tcp_connect(rt, "localhost", port, 10000, &client, &client_source) != 0 ||
        !client || !client_source ||
        flat_runtime_event_subscribe(rt, client_source, "socket", "open", &open_sub) != 0)
        goto done;
    if (wait_pending(rt, listener_sub) != 0 || wait_pending(rt, open_sub) != 0) goto done;
    if (flat_runtime_event_next(rt, listener_sub, coll, pool, NULL, &event) != 1 ||
        get_number(coll, &event, "socketId", &accepted) != 0 ||
        get_number(coll, &event, "sourceId", &accepted_source) != 0 ||
        !accepted || !accepted_source) goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    if (flat_runtime_event_next(rt, open_sub, coll, pool, NULL, &event) != 1 ||
        event.tag != VAL_NULL) goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    /* Verify server-to-client and client-to-server payloads through runtime events. */
    {
        uint64_t recv_sub = 0;
        if (flat_runtime_event_subscribe(rt, client_source, "socket", "receive", &recv_sub) != 0 ||
            flat_runtime_tcp_send(rt, accepted, payload, sizeof payload) != 0 ||
            wait_pending(rt, recv_sub) != 0 ||
            flat_runtime_event_next(rt, recv_sub, coll, pool, NULL, &event) != 1 ||
            flat_obj_get(coll, event.u.coll_id, "data", &value) != 0 || value.tag != VAL_STR_REF)
            goto done;
        {
            size_t len = 0; const uint8_t *bytes = flat_pool_read(pool, value.u.ref_id, &len);
            if (!bytes || len != sizeof payload || memcmp(bytes, payload, len) != 0) goto done;
        }
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    }
    {
        uint64_t recv_sub = 0;
        if (flat_runtime_event_subscribe(rt, accepted_source, "socket", "receive", &recv_sub) != 0 ||
            flat_runtime_tcp_send(rt, client, payload, sizeof payload) != 0 ||
            wait_pending(rt, recv_sub) != 0 ||
            flat_runtime_event_next(rt, recv_sub, coll, pool, NULL, &event) != 1 ||
            flat_obj_get(coll, event.u.coll_id, "data", &value) != 0 || value.tag != VAL_STR_REF)
            goto done;
        {
            size_t len = 0; const uint8_t *bytes = flat_pool_read(pool, value.u.ref_id, &len);
            if (!bytes || len != sizeof payload || memcmp(bytes, payload, len) != 0) goto done;
        }
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    }
    /* Force the first IPv4 candidate to a recently closed local port. Its
     * asynchronous refusal must advance to the second candidate, where the
     * loopback server is listening, without resetting the original deadline. */
    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 16, &fallback_listener,
                                &fallback_listener_source, &fallback_port) != 0 || !fallback_port ||
        flat_runtime_event_subscribe(rt, fallback_listener_source, "socket", "connection",
                                     &fallback_listener_sub) != 0 ||
        flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 4, &fallback_reserve_listener,
                                &listener_source, &rejected_port) != 0 || !rejected_port ||
        flat_runtime_tcp_stop(rt, fallback_reserve_listener) != 0 ||
        flat_runtime_tcp_test_connect_fallback(rt, rejected_port, fallback_port, 5000,
                                               &fallback_client, &fallback_source) != 0 ||
        !fallback_client || !fallback_source ||
        flat_runtime_event_subscribe(rt, fallback_source, "socket", "open", &fallback_open_sub) != 0 ||
        wait_pending(rt, fallback_open_sub) != 0 ||
        wait_pending(rt, fallback_listener_sub) != 0 ||
        flat_runtime_tcp_peer_state(rt, fallback_client) != 1)
        goto done;
    if (flat_runtime_event_next(rt, fallback_listener_sub, coll, pool, NULL, &event) != 1 ||
        get_number(coll, &event, "socketId", &fallback_accepted) != 0 ||
        get_number(coll, &event, "sourceId", &fallback_accepted_source) != 0 ||
        !fallback_accepted || !fallback_accepted_source)
        goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    if (flat_runtime_event_next(rt, fallback_open_sub, coll, pool, NULL, &event) != 1 ||
        event.tag != VAL_NULL)
        goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    if (flat_runtime_tcp_close(rt, fallback_client) != 0 ||
        flat_runtime_tcp_close(rt, fallback_accepted) != 0 ||
        flat_runtime_tcp_stop(rt, fallback_listener) != 0)
        goto done;

    /* Deterministically exercise the runtime-owned connect deadline and event order. */
    if (flat_runtime_tcp_test_pending_timeout(rt, 30, &timeout_client, &timeout_source) != 0 ||
        !timeout_client || !timeout_source ||
        flat_runtime_event_subscribe(rt, timeout_source, "socket", "error", &timeout_error_sub) != 0 ||
        flat_runtime_event_subscribe(rt, timeout_source, "socket", "close", &timeout_close_sub) != 0 ||
        wait_pending(rt, timeout_error_sub) != 0 || wait_pending(rt, timeout_close_sub) != 0)
        goto done;
    if (flat_runtime_event_next(rt, timeout_error_sub, coll, pool, NULL, &event) != 1 ||
        event.tag != VAL_OBJECT ||
        flat_obj_get(coll, event.u.coll_id, "category", &value) != 0 ||
        value.tag != VAL_STR_INLINE || value.u.ins.len != 7 ||
        memcmp(value.u.ins.bytes, "timeout", 7) != 0)
        goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    if (flat_runtime_event_next(rt, timeout_close_sub, coll, pool, NULL, &event) != 1 ||
        event.tag != VAL_NULL) goto done;
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    if (flat_runtime_tcp_peer_state(rt, client) != 1 ||
        flat_runtime_tcp_close(rt, client) != 0 ||
        flat_runtime_tcp_connect(rt, "localhost", port, 10000, &cancelled_client, &cancelled_source) != 0 ||
        !cancelled_client || !cancelled_source ||
        flat_runtime_tcp_close(rt, cancelled_client) != 0 ||
        flat_runtime_tcp_close(rt, accepted) != 0 ||
        flat_runtime_tcp_stop(rt, listener) != 0) goto done;
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (rt) flat_runtime_destroy(rt);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc) fprintf(stderr, "runtime TCP async DNS test failed\n");
    else printf("runtime-tcp-async-dns-OK\n");
    return rc;
}
