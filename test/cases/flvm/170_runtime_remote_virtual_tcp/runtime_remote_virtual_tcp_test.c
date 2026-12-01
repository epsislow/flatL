#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_tcp.h"
#include "flat_value.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime remote virtual tcp failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

typedef struct FakeRemote {
    uint64_t opened_id, sent_id;
    uint32_t timeout_ms;
    uint16_t port;
    char host[256];
    unsigned opens, sends, shutdowns, closes, resumes;
    unsigned char sent[128];
    size_t sent_length;
    int send_backpressure;
} FakeRemote;

static int fake_route(void *context, const char *host, uint16_t port) {
    (void)context; (void)port;
    if (strcmp(host, "remote.example") == 0) return 1;
    if (strcmp(host, "local.example") == 0) return 0;
    return -1;
}
static int fake_open(void *context, uint64_t id, const char *host,
                     uint16_t port, uint32_t timeout_ms) {
    FakeRemote *fake = (FakeRemote *)context;
    fake->opened_id = id; fake->port = port; fake->timeout_ms = timeout_ms;
    snprintf(fake->host, sizeof fake->host, "%s", host); fake->opens++;
    return 0;
}
static int fake_send(void *context, uint64_t id, const void *data, size_t length) {
    FakeRemote *fake = (FakeRemote *)context;
    if (fake->send_backpressure) return 1;
    if (length > sizeof fake->sent) return -1;
    fake->sent_id = id; fake->sent_length = length;
    if (length) memcpy(fake->sent, data, length);
    fake->sends++;
    return 0;
}
static int fake_shutdown(void *context, uint64_t id) {
    FakeRemote *fake = (FakeRemote *)context;
    if (id != fake->opened_id) return -1;
    fake->shutdowns++; return 0;
}
static int fake_close(void *context, uint64_t id) {
    FakeRemote *fake = (FakeRemote *)context;
    if (id != fake->opened_id) return -1;
    fake->closes++; return 0;
}
static void fake_resume(void *context, uint64_t id) {
    FakeRemote *fake = (FakeRemote *)context;
    if (id == fake->opened_id) fake->resumes++;
}

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatRuntimeVirtualTcp *tcp;
    FlatVirtualNet *network = NULL;
    FlatRuntimeVirtualTcpRemoteOps ops;
    FakeRemote fake;
    FlatEventSubscriptionId open_sub = 0, receive_sub = 0, close_sub = 0;
    uint64_t socket_id = 0, source_id = 0;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event;
    int rc = 1;
    static const unsigned char outbound[] = {'o', 'u', 't', 0, '!' };
    static const unsigned char inbound[] = {'i', 'n', 0, '!' };
    memset(&fake, 0, sizeof fake); memset(&ops, 0, sizeof ops); memset(&event, 0, sizeof event);
    ops.route = fake_route; ops.open = fake_open; ops.send = fake_send;
    ops.shutdown_write = fake_shutdown; ops.close = fake_close; ops.resume = fake_resume;
    runtime = flat_runtime_create(NULL); network = flat_virtual_net_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(runtime && network && coll && pool);
    CHECK(flat_runtime_virtual_tcp_attach(runtime, network) == 0);
    tcp = flat_runtime_virtual_tcp_get(runtime);
    CHECK(tcp != NULL);
    CHECK(flat_runtime_virtual_tcp_set_remote_ops(tcp, &ops, &fake) == 0);

    CHECK(flat_runtime_virtual_tcp_connect(tcp, "remote.example", 443, 5000,
            &socket_id, &source_id) == 0);
    CHECK(socket_id && source_id && socket_id >= UINT64_C(0x40000000) && socket_id < UINT64_C(0x80000000));
    CHECK(fake.opens == 1 && fake.opened_id == socket_id && fake.port == 443 &&
          fake.timeout_ms == 5000 && strcmp(fake.host, "remote.example") == 0);
    CHECK(flat_runtime_virtual_tcp_peer_state(tcp, socket_id) == 3);
    CHECK(flat_runtime_event_subscribe(runtime, source_id, "socket", "open", &open_sub) == 0);
    CHECK(flat_runtime_event_subscribe(runtime, source_id, "socket", "receive", &receive_sub) == 0);
    CHECK(flat_runtime_event_subscribe(runtime, source_id, "socket", "close", &close_sub) == 0);
    CHECK(flat_runtime_event_pending(runtime, open_sub) == 0);
    CHECK(flat_runtime_virtual_tcp_remote_open(tcp, socket_id) == 0);
    CHECK(flat_runtime_event_pending(runtime, open_sub) == 1);
    CHECK(flat_runtime_event_next(runtime, open_sub, coll, pool, NULL, &event) == 1);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_virtual_tcp_peer_state(tcp, socket_id) == 1);

    CHECK(flat_runtime_virtual_tcp_send(tcp, socket_id, outbound, sizeof outbound) == 0);
    CHECK(fake.sends == 1 && fake.sent_id == socket_id && fake.sent_length == sizeof outbound &&
          memcmp(fake.sent, outbound, sizeof outbound) == 0);
    fake.send_backpressure = 1;
    CHECK(flat_runtime_virtual_tcp_send(tcp, socket_id, outbound, sizeof outbound) == 1);
    fake.send_backpressure = 0;
    CHECK(flat_runtime_virtual_tcp_remote_receive(tcp, socket_id, inbound, sizeof inbound, 0) == 0);
    CHECK(flat_runtime_event_pending(runtime, receive_sub) == 1);
    CHECK(flat_runtime_event_next(runtime, receive_sub, coll, pool, NULL, &event) == 1);
    {
        FlatValue data; const unsigned char *bytes; size_t length = 0;
        memset(&data, 0, sizeof data);
        CHECK(flat_obj_get(coll, event.u.coll_id, "data", &data) == 0 && data.tag == VAL_STR_REF);
        bytes = flat_pool_read(pool, data.u.ref_id, &length);
        CHECK(bytes && length == sizeof inbound && memcmp(bytes, inbound, length) == 0);
        flat_value_release(coll, pool, &data);
    }
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    /* Remote frames remain retryable when a WAIT subscriber reaches capacity.
       Consuming one event signals the transport owner to retry the same frame. */
    {
        unsigned i;
        unsigned char byte = 'q';
        for (i = 0; i < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i)
            CHECK(flat_runtime_virtual_tcp_remote_receive(tcp, socket_id, &byte, 1, 0) == 0);
        CHECK(flat_runtime_virtual_tcp_remote_receive(tcp, socket_id, &byte, 1, 0) == -2);
        CHECK(flat_runtime_event_next(runtime, receive_sub, coll, pool, NULL, &event) == 1);
        flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        flat_runtime_virtual_tcp_event_consumed(tcp, source_id);
        CHECK(fake.resumes == 1);
        CHECK(flat_runtime_virtual_tcp_remote_receive(tcp, socket_id, &byte, 1, 0) == 0);
        for (i = 0; i < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i) {
            CHECK(flat_runtime_event_next(runtime, receive_sub, coll, pool, NULL, &event) == 1);
            flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        }
        CHECK(flat_runtime_event_pending(runtime, receive_sub) == 0);
    }
    CHECK(flat_runtime_virtual_tcp_shutdown_write(tcp, socket_id) == 0 && fake.shutdowns == 1);
    CHECK(flat_runtime_virtual_tcp_remote_receive(tcp, socket_id, NULL, 0, 1) == 0);
    CHECK(flat_runtime_virtual_tcp_peer_state(tcp, socket_id) == 2);
    CHECK(flat_runtime_event_pending(runtime, receive_sub) == 1);
    CHECK(flat_runtime_event_next(runtime, receive_sub, coll, pool, NULL, &event) == 1);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_virtual_tcp_close(tcp, socket_id) == 0 && fake.closes == 1);
    socket_id = 0;
    CHECK(flat_runtime_event_pending(runtime, close_sub) == 1);

    CHECK(flat_runtime_event_unsubscribe(runtime, open_sub) == 0); open_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(runtime, receive_sub) == 0); receive_sub = 0;
    CHECK(flat_runtime_event_unsubscribe(runtime, close_sub) == 0); close_sub = 0;
    CHECK(flat_runtime_destroy(runtime) == 0); runtime = NULL;
    CHECK(flat_virtual_net_destroy(network) == FLAT_VIRTUAL_NET_OK); network = NULL;
    rc = 0;
done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (runtime && open_sub) (void)flat_runtime_event_unsubscribe(runtime, open_sub);
    if (runtime && receive_sub) (void)flat_runtime_event_unsubscribe(runtime, receive_sub);
    if (runtime && close_sub) (void)flat_runtime_event_unsubscribe(runtime, close_sub);
    if (runtime && socket_id) (void)flat_runtime_virtual_tcp_close(flat_runtime_virtual_tcp_get(runtime), socket_id);
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    if (network) (void)flat_virtual_net_destroy(network);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("runtime-remote-virtual-tcp-ok");
    return rc;
}
