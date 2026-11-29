#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include "flat_sync.h"
#include <stdio.h>
#include <string.h>

#define PRODUCERS 4
#define PER_PRODUCER 32
#define TOTAL (PRODUCERS * PER_PRODUCER)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
typedef struct { FlatRuntime *runtime; uint64_t socket_id; uint16_t destination_port; unsigned producer; int failed; } SenderArgs;
static void *sender_thread(void *opaque) {
    SenderArgs *a = (SenderArgs *)opaque;
    unsigned i;
    for (i = 0; i < PER_PRODUCER; ++i) {
        unsigned char payload[2];
        payload[0] = (unsigned char)a->producer; payload[1] = (unsigned char)i;
        if (flat_runtime_udp_send_to(a->runtime, a->socket_id, "127.0.0.1", a->destination_port, payload, sizeof payload) != 0) {
            a->failed = 1; break;
        }
    }
    return NULL;
}
static int receive_one(FlatUdpDescriptor fd, unsigned char *buf, size_t cap) {
    FlatTcpAddress remote; long n; int tries;
    for (tries = 0; tries < 600; ++tries) {
        n = flat_udp_socket_receive_from(fd, buf, cap, &remote);
        if (n != FLAT_UDP_IO_WOULD_BLOCK) return (int)n;
        pause_ms(2);
    }
    return -99;
}
int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR, receiver_b = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, recv_addr, recv_addr_b;
    uint64_t a = 0, b = 0, source = 0; uint16_t port = 0, port_b = 0;
    FlatThread threads[PRODUCERS]; SenderArgs args[PRODUCERS]; int started[PRODUCERS] = {0};
    unsigned seen[PRODUCERS] = {0}, received = 0, i; int rc = 1;
    unsigned char buf[16];
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp concurrency failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
    memset(threads, 0, sizeof threads); memset(args, 0, sizeof args);
    rt = flat_runtime_create(NULL); CHECK(rt != NULL);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &receiver, &recv_addr) == 0);
    CHECK(flat_udp_socket_bind(&any, &receiver_b, &recv_addr_b) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &a, &source, &port) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &b, &source, &port_b) == 0);
    flat_runtime_udp_test_force_would_block(rt, 1);
    for (i = 0; i < PRODUCERS; ++i) {
        args[i].runtime = rt; args[i].socket_id = a; args[i].destination_port = recv_addr.port; args[i].producer = i;
        CHECK(flat_thread_create(&threads[i], sender_thread, &args[i]) == 0); started[i] = 1;
    }
    for (i = 0; i < PRODUCERS; ++i) { CHECK(flat_thread_join(&threads[i]) == 0); started[i] = 0; CHECK(!args[i].failed); }
    /* A second socket has an independent outbound FIFO while the first is busy. */
    { const unsigned char marker[] = {0xb2, 0x7f};
      CHECK(flat_runtime_udp_send_to(rt, b, "127.0.0.1", recv_addr_b.port, marker, sizeof marker) == 0); }
    flat_runtime_udp_test_force_would_block(rt, 0);
    /* Every producer's sequence must remain ordered, even though interleaving
       between producers is intentionally unspecified. */
    while (received < TOTAL) {
        int n = receive_one(receiver, buf, sizeof buf);
        CHECK(n == 2 && buf[0] < PRODUCERS && buf[1] == (unsigned char)seen[buf[0]]);
        seen[buf[0]]++; received++;
    }
    for (i = 0; i < PRODUCERS; ++i) CHECK(seen[i] == PER_PRODUCER);
    { const unsigned char marker[] = {0xb2, 0x7f};
      CHECK(receive_one(receiver_b, buf, sizeof buf) == 2 && memcmp(buf, marker, sizeof marker) == 0); }
    CHECK(flat_runtime_udp_close(rt, a) == 0);
    CHECK(flat_runtime_udp_close(rt, b) == 0);
    /* Close with pending datagrams must discard the whole queue. */
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &a, &source, &port) == 0);
    flat_runtime_udp_test_force_would_block(rt, 1);
    for (i = 0; i < 10; ++i) { unsigned char v = (unsigned char)i;
        CHECK(flat_runtime_udp_send_to(rt, a, "127.0.0.1", recv_addr.port, &v, 1) == 0);
    }
    CHECK(flat_runtime_udp_close(rt, a) == 0);
    flat_runtime_udp_test_force_would_block(rt, 0);
    pause_ms(50);
    CHECK(flat_udp_socket_receive_from(receiver, buf, sizeof buf, &recv_addr) == FLAT_UDP_IO_WOULD_BLOCK);
    rc = 0;
done:
    for (i = 0; i < PRODUCERS; ++i) if (started[i]) (void)flat_thread_join(&threads[i]);
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver);
    if (receiver_b != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver_b);
    if (rt && flat_runtime_destroy(rt) != 0) { fprintf(stderr, "runtime destroy failed\n"); rc = 1; }
    if (rc == 0) puts("runtime-udp-concurrency-ok");
    return rc;
}
