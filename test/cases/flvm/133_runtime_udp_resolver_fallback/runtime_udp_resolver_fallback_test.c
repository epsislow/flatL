#ifdef _WIN32
#include <windows.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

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

static int choose_fallback_loopback(char *host, size_t capacity, int *out_first_family) {
    struct addrinfo hints, *results = NULL, *it;
    int first_family = 0, selected = 0;
    if (out_first_family) *out_first_family = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    if (getaddrinfo("localhost", "9", &hints, &results) != 0) return -1;
    for (it = results; it; it = it->ai_next) {
        if (it->ai_family != AF_INET && it->ai_family != AF_INET6) continue;
        if (!first_family) { first_family = it->ai_family; continue; }
        if (it->ai_family == first_family) continue;
        if (it->ai_family == AF_INET) {
            if (capacity < sizeof "127.0.0.1") break;
            memcpy(host, "127.0.0.1", sizeof "127.0.0.1");
        } else {
            if (capacity < sizeof "::1") break;
            memcpy(host, "::1", sizeof "::1");
        }
        selected = 1;
        if (out_first_family) *out_first_family = first_family;
        break;
    }
    freeaddrinfo(results);
    return selected ? 0 : 1;
}

static int wait_datagram(FlatUdpDescriptor fd, const unsigned char *expected, size_t length) {
    unsigned char buffer[64];
    FlatTcpAddress remote;
    int i;
    long n;
    for (i = 0; i < 1000; ++i) {
        n = flat_udp_socket_receive_from(fd, buffer, sizeof buffer, &remote);
        if (n != FLAT_UDP_IO_WOULD_BLOCK)
            return n == (long)length && (!length || memcmp(buffer, expected, length) == 0) ? 0 : -1;
        pause_ms(2);
    }
    return -1;
}

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress bind_address, bound;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event;
    uint64_t socket_id = 0, source_id = 0, error_sub = 0;
    uint16_t sender_port = 0;
    char fallback_host[32] = {0};
    const unsigned char payload[] = {0x91, 0x00, 0xe7, 0x42};
    int first_family = 0, choose_rc, rc = 1;
    memset(&event, 0, sizeof event);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp resolver fallback failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

    runtime = flat_runtime_create(NULL);
    CHECK(runtime);
    choose_rc = choose_fallback_loopback(fallback_host, sizeof fallback_host, &first_family);
    if (choose_rc == 1) {
        CHECK(flat_runtime_destroy(runtime) == 0);
        runtime = NULL;
        puts("runtime-udp-resolver-fallback-skip");
        return 0;
    }
    CHECK(choose_rc == 0);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(coll && pool);
    /* Pin the worker's first candidate family to the family observed by the
     * probe; the socket and receiver use the opposite family, so fallback is
     * deterministic even if the platform rotates getaddrinfo ordering. */
    CHECK(flat_tcp_address_parse(fallback_host, 0, &bind_address) == 0);
    CHECK(flat_udp_socket_bind(&bind_address, &receiver, &bound) == 0);
    CHECK(flat_runtime_udp_bind(runtime, fallback_host, 0,
                                &socket_id, &source_id, &sender_port) == 0);
    flat_runtime_udp_test_resolver_first_family(runtime, first_family);
    CHECK(flat_runtime_event_subscribe(runtime, source_id, "socket", "error", &error_sub) == 0);

    /* Force the first resolver candidate to fail. The next-family candidate
     * matches the bound socket and must deliver without a transient error. */
    flat_runtime_udp_test_fail_next_send(runtime, socket_id);
    CHECK(flat_runtime_udp_send_to(runtime, socket_id, "localhost", bound.port,
                                   payload, sizeof payload) == 0);
    CHECK(wait_datagram(receiver, payload, sizeof payload) == 0);
    pause_ms(30);
    CHECK(flat_runtime_event_pending(runtime, error_sub) == 0);

    CHECK(flat_runtime_udp_close(runtime, socket_id) == 0);
    socket_id = 0;
    rc = 0;
done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (runtime) {
        if (error_sub) (void)flat_runtime_event_unsubscribe(runtime, error_sub);
        if (socket_id) (void)flat_runtime_udp_close(runtime, socket_id);
        if (flat_runtime_destroy(runtime) != 0) rc = 1;
    }
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) (void)flat_udp_socket_close(receiver);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-resolver-fallback-ok");
    return rc;
}
