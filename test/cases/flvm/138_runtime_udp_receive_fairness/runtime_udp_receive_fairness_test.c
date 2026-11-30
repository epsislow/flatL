#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define HOT_DATAGRAMS 53u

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

static int wait_pending(FlatRuntime *rt, uint64_t sub, unsigned wanted) {
    unsigned i;
    for (i = 0; i < 1500; ++i) {
        if (flat_runtime_event_pending(rt, sub) >= wanted) return 0;
        pause_ms(2);
    }
    return -1;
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

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp receive fairness failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor peer = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, peer_address, hot_destination, quiet_destination;
    uint64_t hot_id = 0, hot_source = 0, hot_sub = 0;
    uint64_t quiet_id = 0, quiet_source = 0, quiet_sub = 0;
    uint16_t hot_port = 0, quiet_port = 0;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event;
    unsigned char payload[2], received[8];
    size_t length;
    unsigned i;
    int rc = 1;

    memset(&event, 0, sizeof event);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                &hot_id, &hot_source, &hot_port) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                &quiet_id, &quiet_source, &quiet_port) == 0);
    CHECK(hot_id && quiet_id && hot_source && quiet_source &&
          hot_port && quiet_port && hot_id != quiet_id);
    CHECK(flat_runtime_event_subscribe(rt, hot_source, "socket", "receive", &hot_sub) == 0);
    CHECK(flat_runtime_event_subscribe(rt, quiet_source, "socket", "receive", &quiet_sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &peer, &peer_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", hot_port, &hot_destination) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", quiet_port, &quiet_destination) == 0);

    /* Queue substantially more than UDP_BATCH_MAX on the first socket, then
       make a second socket readable in the same readiness window. The hot
       socket must not consume the I/O worker indefinitely. */
    for (i = 0; i < HOT_DATAGRAMS; ++i) {
        payload[0] = (unsigned char)(i >> 8);
        payload[1] = (unsigned char)i;
        CHECK(flat_udp_socket_send_to(peer, &hot_destination, payload, sizeof payload) == 2);
    }
    payload[0] = 0xA5;
    payload[1] = 0x5A;
    CHECK(flat_udp_socket_send_to(peer, &quiet_destination, payload, sizeof payload) == 2);

    CHECK(wait_pending(rt, quiet_sub, 1) == 0);
    CHECK(wait_pending(rt, hot_sub, HOT_DATAGRAMS) == 0);

    /* The independently-ready socket progresses while the first socket has
       a backlog. Every hot datagram must still be delivered exactly once and
       in its original per-socket order across multiple receive batches. */
    for (i = 0; i < HOT_DATAGRAMS; ++i) {
        unsigned expected = i;
        CHECK(flat_runtime_event_next(rt, hot_sub, coll, pool, NULL, &event) == 1);
        CHECK(read_payload(coll, pool, &event, received, sizeof received, &length) == 0);
        CHECK(length == 2 && received[0] == (unsigned char)(expected >> 8) &&
              received[1] == (unsigned char)expected);
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
    }
    CHECK(flat_runtime_event_next(rt, quiet_sub, coll, pool, NULL, &event) == 1);
    CHECK(read_payload(coll, pool, &event, received, sizeof received, &length) == 0);
    CHECK(length == 2 && received[0] == 0xA5 && received[1] == 0x5A);
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_pending(rt, hot_sub) == 0);
    CHECK(flat_runtime_event_pending(rt, quiet_sub) == 0);
    CHECK(flat_runtime_udp_state(rt, hot_id) == 1);
    CHECK(flat_runtime_udp_state(rt, quiet_id) == 1);

    CHECK(flat_runtime_event_unsubscribe(rt, hot_sub) == 0); hot_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(rt, quiet_sub) == 0); quiet_sub = 0;
    CHECK(flat_runtime_udp_close(rt, hot_id) == 0); hot_id = 0;
    CHECK(flat_runtime_udp_close(rt, quiet_id) == 0); quiet_id = 0;
    CHECK(flat_runtime_destroy(rt) == 0); rt = NULL;
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (rt) {
        if (hot_sub) (void)flat_runtime_event_unsubscribe(rt, hot_sub);
        if (quiet_sub) (void)flat_runtime_event_unsubscribe(rt, quiet_sub);
        if (hot_id) (void)flat_runtime_udp_close(rt, hot_id);
        if (quiet_id) (void)flat_runtime_udp_close(rt, quiet_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (peer != FLAT_UDP_INVALID_DESCRIPTOR) (void)flat_udp_socket_close(peer);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-receive-fairness-ok");
    return rc;
}
