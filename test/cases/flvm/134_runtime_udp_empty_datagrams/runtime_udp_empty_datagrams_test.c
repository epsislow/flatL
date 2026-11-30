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

static int wait_pending(FlatRuntime *rt, uint64_t sub, int wanted) {
    unsigned i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) >= wanted) return 0;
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
    FlatTcpAddress any, peer_address, destination, remote;
    uint64_t socket_id = 0, source_id = 0, sub = 0;
    uint16_t runtime_port = 0;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event, value;
    const unsigned char payload[] = {0x00, 0xa5, 0xff};
    unsigned char received[16];
    long n;
    int rc = 1;

    memset(&event, 0, sizeof event);
    memset(&value, 0, sizeof value);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp empty datagrams failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

    rt = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                &socket_id, &source_id, &runtime_port) == 0);
    CHECK(socket_id && source_id && runtime_port);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "receive", &sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &peer, &peer_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", runtime_port, &destination) == 0);

    /* A zero-byte datagram must publish a receive event with an empty string,
       not be confused with WOULD_BLOCK or silently discarded. */
    CHECK(flat_udp_socket_send_to(peer, &destination, NULL, 0) == 0);
    CHECK(wait_pending(rt, sub, 1) == 0);
    CHECK(flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0);
    CHECK(value.tag == VAL_STR_INLINE && value.u.ins.len == 0);
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);

    /* Zero-length queued sends still occupy a queue node/count slot. They
       must drain in FIFO order and must not corrupt byte accounting. */
    flat_runtime_udp_test_force_would_block(rt, 1);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, NULL, 0) == 0);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, payload, sizeof payload) == 0);
    flat_runtime_udp_test_force_would_block(rt, 0);

    n = wait_receive(peer, received, sizeof received, &remote);
    CHECK(n == 0);
    n = wait_receive(peer, received, sizeof received, &remote);
    CHECK(n == (long)sizeof payload && memcmp(received, payload, sizeof payload) == 0);

    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0);
    socket_id = 0;
    CHECK(flat_runtime_event_unsubscribe(rt, sub) == 0);
    sub = 0;
    CHECK(flat_runtime_destroy(rt) == 0);
    rt = NULL;
    rc = 0;

done:
    if (event.tag) flat_value_release(coll, pool, &event);
    if (peer != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(peer);
    if (rt) {
        flat_runtime_udp_test_force_would_block(rt, 0);
        if (sub) (void)flat_runtime_event_unsubscribe(rt, sub);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc == 0) puts("runtime-udp-empty-datagrams-ok");
    return rc;
}
