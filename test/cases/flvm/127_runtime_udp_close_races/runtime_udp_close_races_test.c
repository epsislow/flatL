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
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&ts, NULL);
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
static int consume_one(FlatRuntime *rt, uint64_t sub, FlatCollectionPool *c,
                       FlatStringPool *p, int want_null) {
    FlatValue event;
    int rc;
    memset(&event, 0, sizeof event);
    rc = flat_runtime_event_next(rt, sub, c, p, NULL, &event);
    if (rc != 1 || (want_null && event.tag != VAL_NULL)) {
        if (event.tag) flat_value_release(c, p, &event);
        return -1;
    }
    flat_value_release(c, p, &event);
    return 0;
}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp close races failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, bound;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint64_t queued_id = 0, queued_source = 0, queued_close = 0, queued_error = 0;
    uint64_t dns_id = 0, dns_source = 0, dns_close = 0, dns_error = 0;
    uint16_t receiver_port = 0, queued_port = 0, dns_port = 0;
    unsigned char payload[] = {0x51, 0x00, 0xfe};
    unsigned char received[16];
    FlatTcpAddress remote;
    int rc = 1;
    long n;
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(rt && coll && pool);

    /* Close while a WRITE registration and a complete datagram are pending. */
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &receiver, &bound) == 0);
    receiver_port = bound.port;
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &queued_id, &queued_source, &queued_port) == 0);
    CHECK(flat_runtime_event_subscribe(rt, queued_source, "socket", "close", &queued_close) == 0);
    CHECK(flat_runtime_event_subscribe(rt, queued_source, "socket", "error", &queued_error) == 0);
    flat_runtime_udp_test_force_would_block(rt, 1);
    CHECK(flat_runtime_udp_send_to(rt, queued_id, "127.0.0.1", receiver_port, payload, sizeof payload) == 0);
    CHECK(flat_runtime_udp_close(rt, queued_id) == 0); queued_id = 0;
    flat_runtime_udp_test_force_would_block(rt, 0);
    CHECK(wait_pending(rt, queued_close, 1) == 0);
    CHECK(flat_runtime_event_pending(rt, queued_close) == 1);
    CHECK(flat_runtime_event_pending(rt, queued_error) == 0);
    CHECK(consume_one(rt, queued_close, coll, pool, 1) == 0);
    pause_ms(50);
    CHECK(flat_runtime_event_pending(rt, queued_close) == 0);
    CHECK(flat_runtime_event_pending(rt, queued_error) == 0);
    n = flat_udp_socket_receive_from(receiver, received, sizeof received, &remote);
    CHECK(n == FLAT_UDP_IO_WOULD_BLOCK);

    /* A resolver worker owns a hostname job; close wins before DNS is released. */
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &dns_id, &dns_source, &dns_port) == 0);
    CHECK(flat_runtime_event_subscribe(rt, dns_source, "socket", "close", &dns_close) == 0);
    CHECK(flat_runtime_event_subscribe(rt, dns_source, "socket", "error", &dns_error) == 0);
    flat_runtime_udp_test_resolver_hold(rt, 1);
    CHECK(flat_runtime_udp_send_to(rt, dns_id, "localhost", 9, payload, sizeof payload) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 1, 3000) == 0);
    CHECK(flat_runtime_udp_close(rt, dns_id) == 0); dns_id = 0;
    CHECK(wait_pending(rt, dns_close, 1) == 0);
    CHECK(flat_runtime_event_pending(rt, dns_close) == 1);
    flat_runtime_udp_test_resolver_hold(rt, 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 0, 5000) == 0);
    pause_ms(100);
    CHECK(flat_runtime_event_pending(rt, dns_close) == 1);
    CHECK(flat_runtime_event_pending(rt, dns_error) == 0);
    CHECK(consume_one(rt, dns_close, coll, pool, 1) == 0);
    pause_ms(50);
    CHECK(flat_runtime_event_pending(rt, dns_close) == 0);
    CHECK(flat_runtime_event_pending(rt, dns_error) == 0);

    rc = 0;
done:
    if (rt) {
        flat_runtime_udp_test_force_would_block(rt, 0);
        flat_runtime_udp_test_resolver_hold(rt, 0);
        if (queued_id) (void)flat_runtime_udp_close(rt, queued_id);
        if (dns_id) (void)flat_runtime_udp_close(rt, dns_id);
        if (queued_close) (void)flat_runtime_event_unsubscribe(rt, queued_close);
        if (queued_error) (void)flat_runtime_event_unsubscribe(rt, queued_error);
        if (dns_close) (void)flat_runtime_event_unsubscribe(rt, dns_close);
        if (dns_error) (void)flat_runtime_event_unsubscribe(rt, dns_error);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-close-races-ok");
    return rc;
}
