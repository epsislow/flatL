#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_tcp.h"
#include "flat_value.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime virtual tcp bridge failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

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
static int get_number(FlatCollectionPool *coll, const FlatValue *object,
                      const char *key, uint64_t *out) {
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (flat_obj_get(coll, object->u.coll_id, key, &value) == 0 && value.tag == VAL_NUMBER) {
        *out = (uint64_t)value.u.number.payload.f64;
        rc = 0;
    }
    flat_value_release(coll, NULL, &value);
    return rc;
}

int main(void) {
    FlatRuntime *client_runtime = NULL, *server_runtime = NULL;
    FlatRuntimeVirtualTcp *client_tcp = NULL, *server_tcp = NULL;
    FlatVirtualNet *network = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint64_t listener_id = 0, listener_source = 0, client_id = 0, client_source = 0;
    uint64_t server_id = 0, server_source = 0;
    uint16_t bound_port = 0;
    FlatEventSubscriptionId connection_sub = 0, server_open_sub = 0;
    FlatEventSubscriptionId client_open_sub = 0, server_receive_sub = 0, client_receive_sub = 0;
    FlatValue event;
    char text[64];
    int rc = 1;
    unsigned i;
    static const char request[] = "request-with-nul:\0:end";
    static const char reply[] = "reply";
    memset(&event, 0, sizeof event);

    client_runtime = flat_runtime_create(NULL);
    server_runtime = flat_runtime_create(NULL);
    network = flat_virtual_net_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(client_runtime && server_runtime && network && coll && pool);
    CHECK(flat_runtime_virtual_tcp_attach(client_runtime, network) == 0);
    CHECK(flat_runtime_virtual_tcp_attach(server_runtime, network) == 0);
    client_tcp = flat_runtime_virtual_tcp_get(client_runtime);
    server_tcp = flat_runtime_virtual_tcp_get(server_runtime);
    CHECK(client_tcp && server_tcp);

    CHECK(flat_runtime_virtual_tcp_listen(server_tcp, "node-server", 0, 8,
            &listener_id, &listener_source, &bound_port) == 0);
    CHECK(listener_id && listener_source && bound_port);
    CHECK(flat_runtime_event_subscribe(server_runtime, listener_source,
            "socket", "connection", &connection_sub) == 0);
    CHECK(flat_runtime_virtual_tcp_connect(client_tcp, "node-server", bound_port, 10000,
            &client_id, &client_source) == 0);
    CHECK(client_id && client_source);
    CHECK(flat_runtime_event_subscribe(client_runtime, client_source,
            "socket", "open", &client_open_sub) == 0);
    CHECK(flat_runtime_event_pending(server_runtime, connection_sub) == 1);
    CHECK(flat_runtime_event_next(server_runtime, connection_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "transport", text, sizeof text) == 0 && strcmp(text, "tcp") == 0);
    CHECK(get_number(coll, &event, "socketId", &server_id) == 0 && server_id != 0);
    CHECK(get_number(coll, &event, "sourceId", &server_source) == 0 && server_source != 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_subscribe(server_runtime, server_source,
            "socket", "open", &server_open_sub) == 0);
    CHECK(flat_runtime_event_subscribe(server_runtime, server_source,
            "socket", "receive", &server_receive_sub) == 0);
    CHECK(flat_runtime_event_subscribe(client_runtime, client_source,
            "socket", "receive", &client_receive_sub) == 0);
    CHECK(flat_runtime_event_pending(client_runtime, client_open_sub) == 1);
    CHECK(flat_runtime_event_next(client_runtime, client_open_sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_NULL);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_pending(server_runtime, server_open_sub) == 1);
    CHECK(flat_runtime_event_next(server_runtime, server_open_sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_NULL);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    CHECK(flat_runtime_virtual_tcp_send(client_tcp, client_id, request, sizeof request - 1u) == 0);
    CHECK(flat_runtime_event_pending(server_runtime, server_receive_sub) == 1);
    CHECK(flat_runtime_event_next(server_runtime, server_receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0);
    CHECK(memcmp(text, request, sizeof request - 1u) == 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    /* Fill the 256-event subscription queue with one-byte stream writes. The
       257th byte must remain in the virtual stream and resume after consumption. */
    for (i = 0; i < 257u; ++i) {
        unsigned char byte = (unsigned char)('a' + (i % 26u));
        CHECK(flat_runtime_virtual_tcp_send(client_tcp, client_id, &byte, 1) == 0);
    }
    CHECK(flat_runtime_event_pending(server_runtime, server_receive_sub) == FLAT_EVENT_DEFAULT_QUEUE_CAPACITY);
    for (i = 0; i < 257u; ++i) {
        unsigned char expected = (unsigned char)('a' + (i % 26u));
        CHECK(flat_runtime_event_next(server_runtime, server_receive_sub, coll, pool, NULL, &event) == 1);
        CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0);
        CHECK(text[0] == (char)expected && text[1] == '\0');
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    }
    CHECK(flat_runtime_event_pending(server_runtime, server_receive_sub) == 0);

    CHECK(flat_runtime_virtual_tcp_shutdown_write(client_tcp, client_id) == 0);
    CHECK(flat_runtime_event_pending(server_runtime, server_receive_sub) == 1);
    CHECK(flat_runtime_event_next(server_runtime, server_receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0 && text[0] == '\0');
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    /* The client's write half is closed, but the server can still send back. */
    CHECK(flat_runtime_virtual_tcp_peer_state(server_tcp, server_id) == 2);
    CHECK(flat_runtime_virtual_tcp_send(server_tcp, server_id, reply, sizeof reply - 1u) == 0);
    CHECK(flat_runtime_event_pending(client_runtime, client_receive_sub) == 1);
    CHECK(flat_runtime_event_next(client_runtime, client_receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0 && strcmp(text, reply) == 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_virtual_tcp_shutdown_write(server_tcp, server_id) == 0);
    CHECK(flat_runtime_event_pending(client_runtime, client_receive_sub) == 1);
    CHECK(flat_runtime_event_next(client_runtime, client_receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_string(coll, pool, &event, "data", text, sizeof text) == 0 && text[0] == '\0');
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    CHECK(flat_runtime_virtual_tcp_stop(server_tcp, listener_id) == 0);
    CHECK(flat_runtime_virtual_tcp_listener_state(server_tcp, listener_id) == 2);
    CHECK(flat_runtime_event_unsubscribe(client_runtime, client_open_sub) == 0); client_open_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(client_runtime, client_receive_sub) == 0); client_receive_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(server_runtime, server_receive_sub) == 0); server_receive_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(server_runtime, server_open_sub) == 0); server_open_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(server_runtime, connection_sub) == 0); connection_sub = 0;
    CHECK(flat_runtime_virtual_tcp_close(client_tcp, client_id) == 0); client_id = 0;
    CHECK(flat_runtime_virtual_tcp_close(server_tcp, server_id) == 0); server_id = 0;
    CHECK(flat_runtime_destroy(client_runtime) == 0); client_runtime = NULL; client_tcp = NULL;
    CHECK(flat_runtime_destroy(server_runtime) == 0); server_runtime = NULL; server_tcp = NULL;
    CHECK(flat_virtual_net_destroy(network) == FLAT_VIRTUAL_NET_OK); network = NULL;
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (client_runtime && client_open_sub) (void)flat_runtime_event_unsubscribe(client_runtime, client_open_sub);
    if (client_runtime && client_receive_sub) (void)flat_runtime_event_unsubscribe(client_runtime, client_receive_sub);
    if (server_runtime && connection_sub) (void)flat_runtime_event_unsubscribe(server_runtime, connection_sub);
    if (server_runtime && server_open_sub) (void)flat_runtime_event_unsubscribe(server_runtime, server_open_sub);
    if (server_runtime && server_receive_sub) (void)flat_runtime_event_unsubscribe(server_runtime, server_receive_sub);
    if (client_runtime && flat_runtime_destroy(client_runtime) != 0) rc = 1;
    if (server_runtime && flat_runtime_destroy(server_runtime) != 0) rc = 1;
    if (network) (void)flat_virtual_net_destroy(network);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-virtual-tcp-bridge-ok");
    return rc;
}
