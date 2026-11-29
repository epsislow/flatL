#include "flat_udp_transport.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#define TEST_SLEEP() Sleep(1)
#else
#include <time.h>
#define TEST_SLEEP() do { struct timespec ts = {0, 1000000L}; nanosleep(&ts, NULL); } while (0)
#endif

static long wait_receive(FlatUdpDescriptor socket, void *buffer, size_t capacity,
                         FlatTcpAddress *remote) {
    int i;
    for (i = 0; i < 2000; ++i) {
        long result = flat_udp_socket_receive_from(socket, buffer, capacity, remote);
        if (result != FLAT_UDP_IO_WOULD_BLOCK) return result;
        TEST_SLEEP();
    }
    return FLAT_UDP_IO_ERROR;
}

int main(void) {
    FlatTcpAddress loopback, bound, sender_a, sender_b, ipv6, v6_bound, invalid_address;
    FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatUdpDescriptor a = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatUdpDescriptor b = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatUdpDescriptor v6 = FLAT_UDP_INVALID_DESCRIPTOR;
    uint16_t sender_a_port = 0;
    int ipv6_tested = 0;
    unsigned char buffer[32];
    const unsigned char first[] = {'A', 0, 'B'};
    const unsigned char second[] = {'s', 'e', 'c', 'o', 'n', 'd'};
    const unsigned char third[] = {0xff, 0x00, 0x7f, 0x80};
    const unsigned char large[] = "datagram-too-large";
    long got;
    int rc = 1;

    if (flat_udp_platform_init() != 0) return 2;
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "udp test failed at line %d: %s\n", __LINE__, #expr); goto done; } } while (0)
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &loopback) == 0);
    CHECK(flat_tcp_address_parse("::1", 0, &ipv6) == 0 && ipv6.family == 6);
    CHECK(flat_tcp_address_parse("localhost", 0, &invalid_address) != 0);
    CHECK(flat_udp_socket_send_to(FLAT_UDP_INVALID_DESCRIPTOR, &loopback, first, sizeof first) == FLAT_UDP_IO_ERROR);
    CHECK(flat_udp_socket_receive_from(FLAT_UDP_INVALID_DESCRIPTOR, buffer, sizeof buffer, NULL) == FLAT_UDP_IO_ERROR);
    CHECK(flat_udp_socket_bind(&loopback, &receiver, &bound) == 0 && bound.port != 0);
    CHECK(flat_udp_socket_receive_from(receiver, buffer, 0, NULL) == FLAT_UDP_IO_ERROR);
    CHECK(flat_udp_socket_bind(&loopback, &a, &sender_a) == 0);
    CHECK(flat_udp_socket_bind(&loopback, &b, &sender_b) == 0);
    CHECK(sender_a.port != sender_b.port);

    CHECK(flat_udp_socket_receive_from(receiver, buffer, sizeof buffer, NULL) == FLAT_UDP_IO_WOULD_BLOCK);
    if (flat_udp_socket_send_to(a, &bound, first, sizeof first) != (long)sizeof first ||
        flat_udp_socket_send_to(b, &bound, second, sizeof second) != (long)sizeof second ||
        flat_udp_socket_send_to(a, &bound, third, sizeof third) != (long)sizeof third) { fprintf(stderr, "send stage failed\n"); goto done; }

    got = wait_receive(receiver, buffer, sizeof buffer, &sender_a);
    CHECK(got == (long)sizeof first && memcmp(buffer, first, sizeof first) == 0 && sender_a.port != 0);
    sender_a_port = sender_a.port;
    got = wait_receive(receiver, buffer, sizeof buffer, &sender_b);
    CHECK(got == (long)sizeof second && memcmp(buffer, second, sizeof second) == 0 &&
          sender_b.port != 0 && sender_b.port != sender_a_port);
    got = wait_receive(receiver, buffer, sizeof buffer, &sender_a);
    if (got != (long)sizeof third || memcmp(buffer, third, sizeof third) != 0 ||
        sender_a.port != sender_a_port) { fprintf(stderr, "third datagram failed got=%ld port=%u expected=%u\n", got, sender_a.port, sender_a_port); goto done; }

    /* Empty UDP payloads are real datagrams, not EOF/no-data. */
    CHECK(flat_udp_socket_send_to(a, &bound, NULL, 0) == 0);
    got = wait_receive(receiver, buffer, sizeof buffer, &sender_a);
    CHECK(got == 0 && sender_a.port == sender_a_port);

    /* A too-small receive buffer consumes the datagram but reports truncation. */
    CHECK(flat_udp_socket_send_to(b, &bound, large, sizeof large) == (long)sizeof large);
    got = wait_receive(receiver, buffer, 4, NULL);
    CHECK(got == FLAT_UDP_IO_TRUNCATED);

    CHECK(flat_udp_socket_get_local_address(receiver, &bound) == 0 && bound.port != 0);
    if (flat_udp_socket_bind(&ipv6, &v6, &v6_bound) == 0) {
        CHECK(v6_bound.port != 0 && flat_udp_socket_send_to(v6, &v6_bound, third, sizeof third) == (long)sizeof third);
        got = wait_receive(v6, buffer, sizeof buffer, &sender_a);
        CHECK(got == (long)sizeof third && memcmp(buffer, third, sizeof third) == 0 && sender_a.family == 6);
        ipv6_tested = 1;
    }

    rc = 0;
done:
    if (v6 != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(v6);
    if (b != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(b);
    if (a != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(a);
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver);
    if (flat_udp_platform_cleanup() != 0) rc = 1;
    if (rc == 0) printf("udp-transport-ok ipv6=%s\n", ipv6_tested ? "tested" : "unavailable");
    else fprintf(stderr, "udp-transport-failed\n");
    return rc;
}
