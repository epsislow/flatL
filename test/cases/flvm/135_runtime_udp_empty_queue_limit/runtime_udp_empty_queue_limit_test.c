#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include <stdio.h>
#include <string.h>

#define EMPTY_QUEUE_LIMIT 128u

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
    FlatTcpAddress any, peer_address;
    uint64_t socket_id = 0, source_id = 0;
    uint16_t runtime_port = 0;
    unsigned char byte = 0;
    unsigned i;
    long n;
    int rc = 1;

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp empty queue limit failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

    rt = flat_runtime_create(NULL);
    CHECK(rt != NULL);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0,
                                &socket_id, &source_id, &runtime_port) == 0);
    CHECK(socket_id && source_id && runtime_port);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &peer, &peer_address) == 0);

    /* Empty datagrams use no byte budget, but each still consumes one of the
       bounded per-socket and runtime queue-count slots. */
    flat_runtime_udp_test_force_would_block(rt, 1);
    for (i = 0; i < EMPTY_QUEUE_LIMIT; ++i) {
        CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                       peer_address.port, NULL, 0) == 0);
    }
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, NULL, 0) != 0);

    /* Releasing backpressure must drain every queued empty datagram as its
       own packet, without collapsing them or leaving the socket poisoned. */
    flat_runtime_udp_test_force_would_block(rt, 0);
    for (i = 0; i < EMPTY_QUEUE_LIMIT; ++i) {
        n = wait_receive(peer, &byte, sizeof byte, NULL);
        CHECK(n == 0);
    }

    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1",
                                   peer_address.port, NULL, 0) == 0);
    n = wait_receive(peer, &byte, sizeof byte, NULL);
    CHECK(n == 0);
    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0);
    socket_id = 0;
    CHECK(flat_runtime_destroy(rt) == 0);
    rt = NULL;
    rc = 0;

done:
    if (rt) {
        flat_runtime_udp_test_force_would_block(rt, 0);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (peer != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(peer);
    if (rc == 0) puts("runtime-udp-empty-queue-limit-ok");
    return rc;
}
