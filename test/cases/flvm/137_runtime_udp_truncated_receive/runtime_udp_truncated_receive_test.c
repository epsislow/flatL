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
static int wait_event(FlatRuntime *rt, uint64_t sub, FlatCollectionPool *c,
                      FlatStringPool *p, FlatValue *event) {
    unsigned i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0)
            return flat_runtime_event_next(rt, sub, c, p, NULL, event) == 1 ? 0 : -1;
        pause_ms(2);
    }
    return -1;
}
static int wait_no_pending(FlatRuntime *rt, uint64_t sub) {
    unsigned i;
    for (i = 0; i < 30; ++i) {
        if (flat_runtime_event_pending(rt, sub) != 0) return -1;
        pause_ms(2);
    }
    return 0;
}
static int check_field(FlatCollectionPool *c, FlatStringPool *p,
                       FlatValue *event, const char *key, const char *expected) {
    FlatValue value; int ok;
    memset(&value, 0, sizeof value);
    ok = flat_obj_get(c, event->u.coll_id, key, &value) == 0 &&
         flat_value_str_equal_cstr(&value, p, expected, strlen(expected));
    flat_value_release(c, p, &value);
    return ok;
}
int main(void) {
    FlatRuntime *rt = NULL;
    FlatUdpDescriptor peer = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress any, peer_address, destination;
    uint64_t socket_id = 0, source_id = 0, receive_sub = 0, error_sub = 0;
    uint16_t runtime_port = 0;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue event, value; unsigned char oversized[128], normal[23];
    const uint8_t *data; size_t length = 0; int rc = 1;
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp truncated receive failed line %d: %s\\n", __LINE__, #x); goto done; } } while (0)
    memset(oversized, 0xA7, sizeof oversized);
    memset(normal, 0, sizeof normal);
    { size_t i; for (i = 0; i < sizeof normal; ++i) normal[i] = (unsigned char)(i * 13u + 5u); }
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &socket_id, &source_id, &runtime_port) == 0);
    CHECK(socket_id && source_id && runtime_port);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "receive", &receive_sub) == 0);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "error", &error_sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &any) == 0);
    CHECK(flat_udp_socket_bind(&any, &peer, &peer_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", runtime_port, &destination) == 0);

    /* Force a small runtime receive buffer so truncation is deterministic on every OS. */
    flat_runtime_udp_test_receive_capacity(rt, 64);
    CHECK(flat_udp_socket_send_to(peer, &destination, oversized, sizeof oversized) == (long)sizeof oversized);
    CHECK(wait_event(rt, error_sub, coll, pool, &event) == 0 && event.tag == VAL_OBJECT);
    CHECK(check_field(coll, pool, &event, "operation", "receive"));
    CHECK(check_field(coll, pool, &event, "category", "truncated"));
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(wait_no_pending(rt, receive_sub) == 0);

    /* The truncated datagram is consumed, no partial payload leaks, and the socket recovers. */
    CHECK(flat_udp_socket_send_to(peer, &destination, normal, sizeof normal) == (long)sizeof normal);
    CHECK(wait_event(rt, receive_sub, coll, pool, &event) == 0 && event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
    data = flat_pool_read(pool, value.u.ref_id, &length);
    CHECK(data && length == sizeof normal && memcmp(data, normal, sizeof normal) == 0);
    flat_value_release(coll, pool, &value); memset(&value, 0, sizeof value);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(wait_no_pending(rt, error_sub) == 0);
    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);

    flat_runtime_udp_test_receive_capacity(rt, 0);
    CHECK(flat_runtime_event_unsubscribe(rt, receive_sub) == 0); receive_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(rt, error_sub) == 0); error_sub = 0;
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0); socket_id = 0;
    CHECK(flat_runtime_destroy(rt) == 0); rt = NULL;
    rc = 0;
done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (value.tag && coll && pool) flat_value_release(coll, pool, &value);
    if (rt) {
        flat_runtime_udp_test_receive_capacity(rt, 0);
        if (receive_sub) (void)flat_runtime_event_unsubscribe(rt, receive_sub);
        if (error_sub) (void)flat_runtime_event_unsubscribe(rt, error_sub);
        if (socket_id) (void)flat_runtime_udp_close(rt, socket_id);
        if (flat_runtime_destroy(rt) != 0) rc = 1;
    }
    if (peer != FLAT_UDP_INVALID_DESCRIPTOR) (void)flat_udp_socket_close(peer);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-udp-truncated-receive-ok");
    return rc;
}
