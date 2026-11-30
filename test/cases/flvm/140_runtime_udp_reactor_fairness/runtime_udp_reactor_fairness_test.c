#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#define SOCKET_COUNT 70u
#define WAIT_ROUNDS 2500u

static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

static int read_payload(FlatCollectionPool *coll, FlatStringPool *pool,
                        FlatValue *event, unsigned char *out, size_t capacity,
                        size_t *out_length) {
    FlatValue value;
    const unsigned char *data;
    size_t length = 0;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (!event || event->tag != VAL_OBJECT ||
        flat_obj_get(coll, event->u.coll_id, "data", &value) != 0) goto done;
    if (value.tag == VAL_STR_REF) data = flat_pool_read(pool, value.u.ref_id, &length);
    else if (value.tag == VAL_STR_INLINE) {
        data = (const unsigned char *)value.u.ins.bytes;
        length = value.u.ins.len;
    } else goto done;
    if ((!data && length) || length > capacity) goto done;
    if (length) memcpy(out, data, length);
    *out_length = length;
    rc = 0;
done:
    flat_value_release(coll, pool, &value);
    return rc;
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp reactor fairness failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor sender = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, sender_address, destination;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint64_t socket_ids[SOCKET_COUNT];
    uint64_t source_ids[SOCKET_COUNT];
    uint64_t subscriptions[SOCKET_COUNT];
    uint16_t ports[SOCKET_COUNT];
    unsigned char payload[2], received[8];
    size_t length;
    FlatValue event;
    unsigned i, round;
    int rc = 1;

    memset(socket_ids, 0, sizeof socket_ids);
    memset(source_ids, 0, sizeof source_ids);
    memset(subscriptions, 0, sizeof subscriptions);
    memset(ports, 0, sizeof ports);
    memset(&event, 0, sizeof event);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(rt && coll && pool);

    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &sender, &sender_address) == 0);

    /* Register more than the I/O service's 64-event batch, then make every
       socket readable before waiting for any one of their events. */
    for (i = 0; i < SOCKET_COUNT; ++i) {
        CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                    &socket_ids[i], &source_ids[i], &ports[i]) == 0);
        CHECK(socket_ids[i] && source_ids[i] && ports[i]);
        CHECK(flat_runtime_event_subscribe(rt, source_ids[i], "socket", "receive",
                                           &subscriptions[i]) == 0);
    }
    for (i = 0; i < SOCKET_COUNT; ++i) {
        CHECK(flat_tcp_address_parse("127.0.0.1", ports[i], &destination) == 0);
        payload[0] = (unsigned char)(i >> 8);
        payload[1] = (unsigned char)i;
        CHECK(flat_udp_socket_send_to(sender, &destination, payload, sizeof payload) == 2);
    }

    /* Every socket must get its own event. This crosses the service's 64-event
       reactor batch boundary and catches starvation behind earlier entries. */
    for (round = 0; round < WAIT_ROUNDS; ++round) {
        unsigned ready = 0;
        for (i = 0; i < SOCKET_COUNT; ++i)
            if (flat_runtime_event_pending(rt, subscriptions[i]) > 0) ready++;
        if (ready == SOCKET_COUNT) break;
        pause_ms(2);
    }
    CHECK(round < WAIT_ROUNDS);

    for (i = 0; i < SOCKET_COUNT; ++i) {
        CHECK(flat_runtime_event_pending(rt, subscriptions[i]) == 1);
        CHECK(flat_runtime_event_next(rt, subscriptions[i], coll, pool, NULL, &event) == 1);
        CHECK(read_payload(coll, pool, &event, received, sizeof received, &length) == 0);
        CHECK(length == 2 && received[0] == (unsigned char)(i >> 8) &&
              received[1] == (unsigned char)i);
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
        CHECK(flat_runtime_event_pending(rt, subscriptions[i]) == 0);
        CHECK(flat_runtime_udp_state(rt, socket_ids[i]) == 1);
    }

    for (i = 0; i < SOCKET_COUNT; ++i) {
        CHECK(flat_runtime_event_unsubscribe(rt, subscriptions[i]) == 0);
        subscriptions[i] = 0;
        CHECK(flat_runtime_udp_close(rt, socket_ids[i]) == 0);
        socket_ids[i] = 0;
    }
    CHECK(flat_runtime_destroy(rt) == 0);
    rt = NULL;
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (rt) {
        for (i = 0; i < SOCKET_COUNT; ++i) {
            if (subscriptions[i]) (void)flat_runtime_event_unsubscribe(rt, subscriptions[i]);
            if (socket_ids[i]) (void)flat_runtime_udp_close(rt, socket_ids[i]);
        }
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (sender != FLAT_UDP_INVALID_DESCRIPTOR) (void)flat_udp_socket_close(sender);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-reactor-fairness-ok");
    return rc;
}
