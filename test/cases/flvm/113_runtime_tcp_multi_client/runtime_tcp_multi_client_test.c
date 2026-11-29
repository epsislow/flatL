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

#define CLIENT_COUNT 16
#define TEST_FAIL() do { \
    fprintf(stderr, "runtime TCP multi-client failure at line %d\n", __LINE__); \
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

static int wait_pending_count(FlatRuntime *rt, uint64_t sub, int wanted) {
    int i;
    for (i = 0; i < 2000; ++i) {
        if (flat_runtime_event_pending(rt, sub) >= wanted) return 0;
        pause_ms(5);
    }
    return -1;
}

static int wait_all_pending(FlatRuntime *rt, const uint64_t *subs, int count) {
    int i, j;
    for (i = 0; i < 2000; ++i) {
        for (j = 0; j < count; ++j)
            if (!subs[j] || flat_runtime_event_pending(rt, subs[j]) < 1) break;
        if (j == count) return 0;
        pause_ms(5);
    }
    return -1;
}

static int get_number(FlatCollectionPool *coll, const FlatValue *obj,
                      const char *key, uint64_t *out) {
    FlatValue v;
    if (!obj || obj->tag != VAL_OBJECT ||
        flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 || v.tag != VAL_NUMBER)
        return -1;
    *out = (uint64_t)flat_number_as_f64(&v);
    return 0;
}

static int get_data_byte(FlatCollectionPool *coll, FlatStringPool *pool,
                         const FlatValue *event, unsigned char *out) {
    FlatValue data;
    size_t length = 0;
    const uint8_t *bytes;
    if (!event || event->tag != VAL_OBJECT ||
        flat_obj_get(coll, event->u.coll_id, "data", &data) != 0 ||
        data.tag != VAL_STR_REF) return -1;
    bytes = flat_pool_read(pool, data.u.ref_id, &length);
    if (!bytes || length != 1) return -1;
    *out = bytes[0];
    return 0;
}

int main(void) {
    FlatRuntime *rt = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event;
    uint64_t listener = 0, listener_source = 0, listener_sub = 0;
    uint64_t clients[CLIENT_COUNT] = {0};
    uint64_t client_sources[CLIENT_COUNT] = {0};
    uint64_t open_subs[CLIENT_COUNT] = {0};
    uint64_t client_recv_subs[CLIENT_COUNT] = {0};
    uint64_t accepted[CLIENT_COUNT] = {0};
    uint64_t accepted_sources[CLIENT_COUNT] = {0};
    uint64_t accepted_recv_subs[CLIENT_COUNT] = {0};
    unsigned char client_payload[CLIENT_COUNT];
    unsigned char ack_payload[CLIENT_COUNT];
    unsigned char seen[CLIENT_COUNT] = {0};
    uint16_t port = 0;
    int i, j, rc = 1;

    memset(&event, 0, sizeof event);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!rt || !coll || !pool) TEST_FAIL();

    if (flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 32, &listener,
                                &listener_source, &port) != 0 || !port ||
        flat_runtime_event_subscribe(rt, listener_source, "socket", "connection",
                                     &listener_sub) != 0)
        TEST_FAIL();

    /* Queue more hostname connects than there are resolver workers. */
    for (i = 0; i < CLIENT_COUNT; ++i) {
        client_payload[i] = (unsigned char)(0x20 + i);
        ack_payload[i] = (unsigned char)(0x80 + i);
        if (flat_runtime_tcp_connect(rt, "localhost", port, 20000,
                                     &clients[i], &client_sources[i]) != 0 ||
            !clients[i] || !client_sources[i] ||
            flat_runtime_event_subscribe(rt, client_sources[i], "socket", "open",
                                         &open_subs[i]) != 0 ||
            flat_runtime_event_subscribe(rt, client_sources[i], "socket", "receive",
                                         &client_recv_subs[i]) != 0)
            TEST_FAIL();
        for (j = 0; j < i; ++j)
            if (clients[j] == clients[i] || client_sources[j] == client_sources[i])
                TEST_FAIL();
    }

    if (wait_pending_count(rt, listener_sub, CLIENT_COUNT) != 0 ||
        wait_all_pending(rt, open_subs, CLIENT_COUNT) != 0)
        TEST_FAIL();

    for (i = 0; i < CLIENT_COUNT; ++i) {
        if (flat_runtime_event_next(rt, listener_sub, coll, pool, NULL, &event) != 1 ||
            get_number(coll, &event, "socketId", &accepted[i]) != 0 ||
            get_number(coll, &event, "sourceId", &accepted_sources[i]) != 0 ||
            !accepted[i] || !accepted_sources[i])
            TEST_FAIL();
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);

        if (flat_runtime_event_next(rt, open_subs[i], coll, pool, NULL, &event) != 1 ||
            event.tag != VAL_NULL)
            TEST_FAIL();
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);

        if (flat_runtime_event_subscribe(rt, accepted_sources[i], "socket", "receive",
                                         &accepted_recv_subs[i]) != 0)
            TEST_FAIL();
        for (j = 0; j < i; ++j)
            if (accepted[j] == accepted[i] ||
                accepted_sources[j] == accepted_sources[i])
                TEST_FAIL();
    }

    /* Each client sends a distinct byte. Match accepted peers by payload rather
     * than assuming that resolver completion order equals accept order. */
    for (i = 0; i < CLIENT_COUNT; ++i)
        if (flat_runtime_tcp_send(rt, clients[i], &client_payload[i], 1) != 0)
            TEST_FAIL();

    if (wait_all_pending(rt, accepted_recv_subs, CLIENT_COUNT) != 0)
        TEST_FAIL();

    for (i = 0; i < CLIENT_COUNT; ++i) {
        unsigned char received = 0;
        int matched = -1;
        if (flat_runtime_event_next(rt, accepted_recv_subs[i], coll, pool, NULL, &event) != 1 ||
            get_data_byte(coll, pool, &event, &received) != 0)
            TEST_FAIL();
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
        for (j = 0; j < CLIENT_COUNT; ++j)
            if (client_payload[j] == received) { matched = j; break; }
        if (matched < 0 || seen[matched]) TEST_FAIL();
        seen[matched] = 1;
        if (flat_runtime_tcp_send(rt, accepted[i], &ack_payload[matched], 1) != 0)
            TEST_FAIL();
    }

    if (wait_all_pending(rt, client_recv_subs, CLIENT_COUNT) != 0)
        TEST_FAIL();
    for (i = 0; i < CLIENT_COUNT; ++i) {
        unsigned char received = 0;
        if (flat_runtime_event_next(rt, client_recv_subs[i], coll, pool, NULL, &event) != 1 ||
            get_data_byte(coll, pool, &event, &received) != 0 ||
            received != ack_payload[i])
            TEST_FAIL();
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
    }

    for (i = 0; i < CLIENT_COUNT; ++i) {
        if (flat_runtime_tcp_close(rt, clients[i]) != 0 ||
            flat_runtime_tcp_close(rt, accepted[i]) != 0)
            TEST_FAIL();
        clients[i] = 0;
        accepted[i] = 0;
    }
    if (flat_runtime_tcp_stop(rt, listener) != 0) TEST_FAIL();
    listener = 0;
    rc = 0;

done:
    flat_value_release(coll, pool, &event);
    if (rt) {
        for (i = 0; i < CLIENT_COUNT; ++i) {
            if (clients[i]) (void)flat_runtime_tcp_close(rt, clients[i]);
            if (accepted[i]) (void)flat_runtime_tcp_close(rt, accepted[i]);
        }
        if (listener) (void)flat_runtime_tcp_stop(rt, listener);
        (void)flat_runtime_destroy(rt);
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc) fprintf(stderr, "runtime TCP multi-client test failed\n");
    else printf("runtime-tcp-multi-client-OK\n");
    return rc;
}
