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

static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    { struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&ts, NULL); }
#endif
}
static int receive_expected(FlatUdpDescriptor fd, const unsigned char *expected, size_t length) {
    unsigned char data[64]; FlatTcpAddress remote; unsigned i; long n;
    for (i = 0; i < 500; ++i) {
        n = flat_udp_socket_receive_from(fd, data, sizeof data, &remote);
        if (n != FLAT_UDP_IO_WOULD_BLOCK)
            return n == (long)length && (!length || memcmp(data, expected, length) == 0) ? 0 : -1;
        pause_ms(2);
    }
    return -1;
}
int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, bound;
    uint64_t socket_id = 0, source_id = 0;
    uint16_t port = 0;
    const unsigned char payload[] = {0x61, 0x00, 0xfe, 0x7f};
    int rc = 1;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp alloc faults failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
    rt = flat_runtime_create(NULL);
    CHECK(rt != NULL);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &receiver, &bound) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &socket_id, &source_id, &port) == 0);

    /* Force the queue path, then fail its node allocation and payload allocation
     * independently. Neither failure may corrupt accounting or poison the socket. */
    flat_runtime_udp_test_force_would_block(rt, 1);
    flat_runtime_udp_test_fail_alloc(rt, 1);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", bound.port, payload, sizeof payload) == 1);
    flat_runtime_udp_test_fail_alloc(rt, 2);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", bound.port, payload, sizeof payload) == 1);
    CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", bound.port, payload, sizeof payload) == 0);
    flat_runtime_udp_test_force_would_block(rt, 0);
    CHECK(receive_expected(receiver, payload, sizeof payload) == 0);
    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0); socket_id = 0;
    rc = 0;
done:
    if (rt) {
        flat_runtime_udp_test_force_would_block(rt, 0);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver);
    if (!rc) puts("runtime-udp-alloc-faults-ok");
    return rc;
}
