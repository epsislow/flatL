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
#include <stdlib.h>
#include <string.h>

#define UDP_PORTABLE_PAYLOAD_MAX 65507u
#define UDP_OVERSIZE (UDP_PORTABLE_PAYLOAD_MAX + 1u)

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

static int wait_pending(FlatRuntime *rt, uint64_t sub) {
    unsigned i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0) return 0;
        pause_ms(2);
    }
    return -1;
}

static long wait_receive(FlatUdpDescriptor fd, void *buffer, size_t capacity,
                         FlatTcpAddress *remote) {
    unsigned i;
    long n;
    for (i = 0; i < 1000; ++i) {
        n = flat_udp_socket_receive_from(fd, buffer, capacity, remote);
        if (n != FLAT_UDP_IO_WOULD_BLOCK) return n;
        pause_ms(2);
    }
    return FLAT_UDP_IO_ERROR;
}

int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor peer = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, peer_address, destination;
    uint64_t socket_id = 0, source_id = 0, sub = 0;
    uint16_t runtime_port = 0;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event, value;
    unsigned char *payload = NULL, *received = NULL;
    size_t i, length = 0;
    const uint8_t *event_data;
    long n;
    int rc = 1;

    memset(&event, 0, sizeof event);
    memset(&value, 0, sizeof value);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp payload limit failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

    payload = (unsigned char *)malloc(UDP_OVERSIZE);
    received = (unsigned char *)malloc(UDP_PORTABLE_PAYLOAD_MAX);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(payload && received && rt && coll && pool);
    for (i = 0; i < UDP_OVERSIZE; ++i)
        payload[i] = (unsigned char)((i * 37u + 11u) & 0xffu);

    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                &socket_id, &source_id, &runtime_port) == 0);
    CHECK(socket_id && source_id && runtime_port);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "receive", &sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &peer, &peer_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", runtime_port, &destination) == 0);

    /* Maximum portable IPv4 UDP payload is received intact as one event. */
    CHECK(flat_udp_socket_send_to(peer, &destination, payload,
                                  UDP_PORTABLE_PAYLOAD_MAX) == (long)UDP_PORTABLE_PAYLOAD_MAX);
    CHECK(wait_pending(rt, sub) == 0);
    CHECK(flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
    event_data = flat_pool_read(pool, value.u.ref_id, &length);
    CHECK(event_data && length == UDP_PORTABLE_PAYLOAD_MAX);
    CHECK(memcmp(event_data, payload, length) == 0);
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);

    /* Outbound maximum-size datagram is byte-exact; one byte over is rejected
       before touching the OS, and the same socket remains usable afterward. */
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, payload,
                                   UDP_PORTABLE_PAYLOAD_MAX) == 0);
    n = wait_receive(peer, received, UDP_PORTABLE_PAYLOAD_MAX, NULL);
    CHECK(n == (long)UDP_PORTABLE_PAYLOAD_MAX);
    CHECK(memcmp(received, payload, UDP_PORTABLE_PAYLOAD_MAX) == 0);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, payload, UDP_OVERSIZE) != 0);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, payload, 3) == 0);
    n = wait_receive(peer, received, UDP_PORTABLE_PAYLOAD_MAX, NULL);
    CHECK(n == 3 && memcmp(received, payload, 3) == 0);
    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);

    CHECK(flat_runtime_event_unsubscribe(rt, sub) == 0);
    sub = 0;
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0);
    socket_id = 0;
    CHECK(flat_runtime_destroy(rt) == 0);
    rt = NULL;
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (peer != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(peer);
    if (rt) {
        if (sub) (void)flat_runtime_event_unsubscribe(rt, sub);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    free(payload);
    free(received);
    if (rc == 0) puts("runtime-udp-payload-limit-ok");
    return rc;
}
