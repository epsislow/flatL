#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_value.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime virtual udp bridge failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

static int get_string(FlatCollectionPool *coll, FlatStringPool *pool,
                      const FlatValue *object, const char *key,
                      char *out, size_t capacity) {
    FlatValue value;
    const unsigned char *data = NULL;
    size_t length = 0;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (flat_obj_get(coll, object->u.coll_id, key, &value) != 0) goto done;
    if (value.tag == VAL_STR_REF) data = flat_pool_read(pool, value.u.ref_id, &length);
    else if (value.tag == VAL_STR_INLINE) {
        data = (const unsigned char *)value.u.ins.bytes;
        length = value.u.ins.len;
    } else goto done;
    if ((!data && length) || length + 1u > capacity) goto done;
    if (length) memcpy(out, data, length);
    out[length] = '\0';
    rc = 0;
done:
    flat_value_release(coll, pool, &value);
    return rc;
}

int main(void) {
    FlatRuntime *runtime_a = NULL, *runtime_b = NULL;
    FlatRuntimeVirtualUdp *udp_a = NULL, *udp_b = NULL;
    FlatVirtualNet *network = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint64_t a_id = 0, a_source = 0, b_id = 0, b_source = 0, sub = 0;
    uint16_t a_port = 0, b_port = 0;
    FlatValue event, value;
    char text[64];
    int rc = 1;
    static const char payload[] = "hello from runtime A";
    unsigned i;
    memset(&event, 0, sizeof event);
    memset(&value, 0, sizeof value);

    runtime_a = flat_runtime_create(NULL);
    runtime_b = flat_runtime_create(NULL);
    network = flat_virtual_net_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(runtime_a && runtime_b && network && coll && pool);
    CHECK(flat_runtime_virtual_udp_attach(runtime_a, network) == 0);
    CHECK(flat_runtime_virtual_udp_attach(runtime_b, network) == 0);
    udp_a = flat_runtime_virtual_udp_get(runtime_a);
    udp_b = flat_runtime_virtual_udp_get(runtime_b);
    CHECK(udp_a && udp_b);
    CHECK(flat_runtime_virtual_udp_bind(udp_a, "node-a", 0, &a_id, &a_source, &a_port) == 0);
    CHECK(flat_runtime_virtual_udp_bind(udp_b, "node-b", 0, &b_id, &b_source, &b_port) == 0);
    CHECK(a_id && a_source && a_port && b_id && b_source && b_port);
    CHECK(flat_runtime_event_subscribe(runtime_b, b_source, "socket", "receive", &sub) == 0);
    CHECK(flat_runtime_virtual_udp_send_to(udp_a, a_id, "node-b", b_port,
                                           payload, sizeof payload - 1u) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_runtime_event_pending(runtime_b, sub) == 1);
    CHECK(flat_runtime_event_next(runtime_b, sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_OBJECT);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0);
    CHECK(strcmp(text, payload) == 0);
    CHECK(get_string(coll, pool, &event, "transport", text, sizeof text) == 0);
    CHECK(strcmp(text, "udp") == 0);
    CHECK(get_string(coll, pool, &event, "remoteAddress", text, sizeof text) == 0);
    CHECK(strcmp(text, "node-a") == 0);
    CHECK(flat_obj_get(coll, event.u.coll_id, "remotePort", &value) == 0);
    CHECK(value.tag == VAL_NUMBER && (uint16_t)value.u.number.payload.f64 == a_port);
    flat_value_release(coll, pool, &value);
    memset(&value, 0, sizeof value);
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);

    /* Empty UDP datagrams are delivered as an empty string, not dropped. */
    CHECK(flat_runtime_virtual_udp_send_to(udp_a, a_id, "node-b", b_port, NULL, 0) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_runtime_event_pending(runtime_b, sub) == 1);
    CHECK(flat_runtime_event_next(runtime_b, sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0 && text[0] == '\0');
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);

    /* Fill the runtime event queue. The next datagram must remain in the
       virtual endpoint until event consumption explicitly resumes delivery. */
    for (i = 0; i < 257u; ++i) {
        unsigned char byte = (unsigned char)('A' + (i % 26u));
        CHECK(flat_runtime_virtual_udp_send_to(udp_a, a_id, "node-b", b_port,
                                               &byte, 1) == FLAT_VIRTUAL_NET_OK);
    }
    CHECK(flat_runtime_event_pending(runtime_b, sub) == FLAT_EVENT_DEFAULT_QUEUE_CAPACITY);
    for (i = 0; i < 257u; ++i) {
        unsigned char expected = (unsigned char)('A' + (i % 26u));
        CHECK(flat_runtime_event_next(runtime_b, sub, coll, pool, NULL, &event) == 1);
        CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0);
        CHECK(text[0] == (char)expected && text[1] == '\0');
        flat_value_release(coll, pool, &event);
        memset(&event, 0, sizeof event);
    }
    CHECK(flat_runtime_event_pending(runtime_b, sub) == 0);

    CHECK(flat_runtime_event_unsubscribe(runtime_b, sub) == 0);
    sub = 0;
    CHECK(flat_runtime_virtual_udp_close(udp_a, a_id) == 0); a_id = 0;
    CHECK(flat_runtime_virtual_udp_close(udp_b, b_id) == 0); b_id = 0;
    CHECK(flat_runtime_destroy(runtime_a) == 0); runtime_a = NULL; udp_a = NULL;
    CHECK(flat_runtime_destroy(runtime_b) == 0); runtime_b = NULL; udp_b = NULL;
    CHECK(flat_virtual_net_destroy(network) == FLAT_VIRTUAL_NET_OK); network = NULL;
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (value.tag && coll && pool) flat_value_release(coll, pool, &value);
    if (sub && runtime_b) (void)flat_runtime_event_unsubscribe(runtime_b, sub);
    if (runtime_a && flat_runtime_destroy(runtime_a) != 0) rc = 1;
    if (runtime_b && flat_runtime_destroy(runtime_b) != 0) rc = 1;
    if (network) (void)flat_virtual_net_destroy(network);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-virtual-udp-bridge-ok");
    return rc;
}
