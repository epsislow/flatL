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
    { struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&ts, NULL); }
#endif
}
static int wait_event(FlatRuntime *rt, uint64_t sub, FlatCollectionPool *c,
                      FlatStringPool *p, FlatValue *event) {
    unsigned i;
    for (i = 0; i < 500; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0)
            return flat_runtime_event_next(rt, sub, c, p, NULL, event) == 1 ? 0 : -1;
        pause_ms(2);
    }
    return -1;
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
    FlatRuntime *rt = NULL; FlatUdpDescriptor receiver = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, receiver_address, destination;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    uint64_t socket_id = 0, source_id = 0, sub = 0; uint16_t port = 0;
    FlatValue event, value; const unsigned char incoming[] = {0x61, 0x00, 0xf2};
    const unsigned char outgoing[] = {0x33, 0x00, 0xc4};
    unsigned fail_at; int rc = 1;
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp event alloc faults failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &receiver, &receiver_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", receiver_address.port, &destination) == 0);

    /* Receive event construction has three independently injectable ownership
     * boundaries: collection, string pool, and binary payload copy. On failure
     * the consumed datagram cannot be restored; the runtime must publish an
     * error, pause that socket safely, and allow close/teardown. */
    for (fail_at = 1; fail_at <= 3; ++fail_at) {
        CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &socket_id, &source_id, &port) == 0);
        CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "error", &sub) == 0);
        flat_runtime_udp_test_fail_alloc(rt, fail_at);
        CHECK(flat_tcp_address_parse("127.0.0.1", port, &destination) == 0);
        CHECK(flat_udp_socket_send_to(receiver, &destination, incoming, sizeof incoming) == (long)sizeof incoming);
        CHECK(wait_event(rt, sub, coll, pool, &event) == 0 && event.tag == VAL_OBJECT);
        CHECK(flat_obj_get(coll, event.u.coll_id, "operation", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "receive", 7));
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
        CHECK(flat_runtime_event_unsubscribe(rt, sub) == 0); sub = 0;
        CHECK(flat_runtime_udp_close(rt, socket_id) == 0); socket_id = 0;
    }

    /* Error event construction has two allocation boundaries. A forced native
     * send error must not leak a partially-built payload or damage the socket. */
    for (fail_at = 1; fail_at <= 2; ++fail_at) {
        CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &socket_id, &source_id, &port) == 0);
        CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "error", &sub) == 0);
        flat_runtime_udp_test_fail_alloc(rt, fail_at);
        flat_runtime_udp_test_fail_next_send(rt, socket_id);
        CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", receiver_address.port,
                                       outgoing, sizeof outgoing) == -1);
        CHECK(flat_runtime_event_pending(rt, sub) == 0);
        CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
        CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", receiver_address.port,
                                       outgoing, sizeof outgoing) == 0);
        CHECK(receive_expected(receiver, outgoing, sizeof outgoing) == 0);
        CHECK(flat_runtime_event_unsubscribe(rt, sub) == 0); sub = 0;
        CHECK(flat_runtime_udp_close(rt, socket_id) == 0); socket_id = 0;
    }
    rc = 0;
done:
    if (event.tag) flat_value_release(coll, pool, &event);
    if (rt) {
        if (sub) (void)flat_runtime_event_unsubscribe(rt, sub);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (receiver != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(receiver);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-event-alloc-faults-ok");
    return rc;
}
