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

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
static int wait_event(FlatRuntime *rt, uint64_t sub, FlatCollectionPool *c,
                      FlatStringPool *p, FlatValue *event) {
    int i;
    for (i = 0; i < 500; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0)
            return flat_runtime_event_next(rt, sub, c, p, NULL, event) == 1 ? 0 : -1;
        pause_ms(2);
    }
    return -1;
}
static int wait_datagram(FlatUdpDescriptor fd, const unsigned char *expected, size_t length) {
    unsigned char buf[64]; FlatTcpAddress remote; int i; long n;
    for (i = 0; i < 500; ++i) {
        n = flat_udp_socket_receive_from(fd, buf, sizeof buf, &remote);
        if (n != FLAT_UDP_IO_WOULD_BLOCK) return n == (long)length && (!length || memcmp(buf, expected, length) == 0) ? 0 : -1;
        pause_ms(2);
    }
    return -1;
}
static int no_datagram(FlatUdpDescriptor fd) {
    unsigned char buf[64]; FlatTcpAddress remote;
    pause_ms(40);
    return flat_udp_socket_receive_from(fd, buf, sizeof buf, &remote) == FLAT_UDP_IO_WOULD_BLOCK ? 0 : -1;
}
int main(void) {
    FlatRuntime *rt = NULL; FlatUdpDescriptor recv_a = FLAT_UDP_INVALID_DESCRIPTOR, recv_b = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, addr_a, addr_b; uint64_t a = 0, b = 0, src_a = 0, src_b = 0, sub_a = 0, sub_b = 0;
    uint16_t port_a = 0, port_b = 0; FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue event, value; const unsigned char pa[] = {0xa1, 0x00, 0xfe}, pb[] = {0xb2, 0x7f}; int rc = 1;
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp send errors failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &recv_a, &addr_a) == 0);
    CHECK(flat_udp_socket_bind(&any, &recv_b, &addr_b) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &a, &src_a, &port_a) == 0);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &b, &src_b, &port_b) == 0);
    CHECK(flat_runtime_event_subscribe(rt, src_a, "socket", "error", &sub_a) == 0);
    CHECK(flat_runtime_event_subscribe(rt, src_b, "socket", "error", &sub_b) == 0);

    /* Fail one queued datagram while a second socket drains normally. */
    flat_runtime_udp_test_force_would_block(rt, 1);
    CHECK(flat_runtime_udp_send_to(rt, a, "127.0.0.1", addr_a.port, pa, sizeof pa) == 0);
    CHECK(flat_runtime_udp_send_to(rt, b, "127.0.0.1", addr_b.port, pb, sizeof pb) == 0);
    flat_runtime_udp_test_fail_next_send(rt, a);
    flat_runtime_udp_test_force_would_block(rt, 0);
    CHECK(wait_event(rt, sub_a, coll, pool, &event) == 0 && event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "operation", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "send", 4));
    CHECK(flat_obj_get(coll, event.u.coll_id, "category", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "io", 2));
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(wait_datagram(recv_b, pb, sizeof pb) == 0);
    CHECK(no_datagram(recv_a) == 0);
    CHECK(flat_runtime_event_pending(rt, sub_b) == 0);

    /* Immediate hard failure also publishes an error and does not send bytes. */
    flat_runtime_udp_test_fail_next_send(rt, b);
    CHECK(flat_runtime_udp_send_to(rt, b, "127.0.0.1", addr_b.port, pa, sizeof pa) == -1);
    CHECK(wait_event(rt, sub_b, coll, pool, &event) == 0 && event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "operation", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "send", 4));
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(no_datagram(recv_b) == 0);
    CHECK(flat_runtime_udp_close(rt, a) == 0); a = 0;
    CHECK(flat_runtime_udp_close(rt, b) == 0); b = 0;
    rc = 0;
done:
    if (event.tag) flat_value_release(coll, pool, &event);
    if (rt) {
        if (sub_a) (void)flat_runtime_event_unsubscribe(rt, sub_a);
        if (sub_b) (void)flat_runtime_event_unsubscribe(rt, sub_b);
        if (a) (void)flat_runtime_udp_close(rt, a);
        if (b) (void)flat_runtime_udp_close(rt, b);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (recv_a != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(recv_a);
    if (recv_b != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(recv_b);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-send-errors-ok");
    return rc;
}
