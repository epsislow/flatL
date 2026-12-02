#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_tunnel_runtime_udp_client.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "udp reconnect failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

typedef struct State {
    unsigned binds, closes, datagrams;
    uint32_t channels[8];
    uint32_t sent_channels[16];
    unsigned char sent_payloads[16][16];
    size_t sent_lengths[16];
} State;

static int route(void *ctx, const char *host, uint16_t port) {
    (void)ctx;
    return (strcmp(host, "remote-a.example") == 0 ||
            strcmp(host, "remote-b.example") == 0 ||
            strcmp(host, "remote-c.example") == 0) && port == 8053 ? 1 : 0;
}
static int send_message(void *ctx, const FlatTunnelMessage *m) {
    State *s = (State *)ctx;
    if (m->type == FLAT_TUNNEL_UDP_BIND) {
        if (s->binds < 8) s->channels[s->binds] = m->channel_id;
        ++s->binds;
    } else if (m->type == FLAT_TUNNEL_UDP_DATAGRAM) {
        unsigned i = s->datagrams++;
        if (i < 16) {
            s->sent_channels[i] = m->channel_id;
            s->sent_lengths[i] = m->data_length;
            if (m->data_length <= sizeof s->sent_payloads[i] && m->data_length)
                memcpy(s->sent_payloads[i], m->data, m->data_length);
        }
    } else if (m->type == FLAT_TUNNEL_UDP_CLOSE) ++s->closes;
    return 0;
}
static int event_byte(FlatCollectionPool *coll, FlatStringPool *pool,
                      const FlatValue *event, unsigned char *out) {
    FlatValue value;
    const unsigned char *data = NULL;
    size_t length = 0;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (flat_obj_get(coll, event->u.coll_id, "data", &value) != 0) goto done;
    if (value.tag == VAL_STR_REF) data = flat_pool_read(pool, value.u.ref_id, &length);
    else if (value.tag == VAL_STR_INLINE) {
        data = (const unsigned char *)value.u.ins.bytes;
        length = value.u.ins.len;
    } else goto done;
    if (length != 1 || !data) goto done;
    *out = data[0];
    rc = 0;
done:
    flat_value_release(coll, pool, &value);
    return rc;
}

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatVirtualNet *network = NULL;
    FlatRuntimeVirtualUdp *udp;
    FlatTunnelRuntimeUdpClient *client = NULL;
    FlatTunnelRuntimeUdpClientConfig config;
    FlatTunnelRuntimeUdpClientCallbacks callbacks;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatEventSubscriptionId sub_a = 0, sub_b = 0, sub_c = 0;
    State state;
    FlatTunnelMessage message;
    FlatValue event;
    uint64_t a = 0, b = 0, c = 0, source_a = 0, source_b = 0, source_c = 0;
    uint16_t port = 0;
    unsigned i;
    unsigned char byte, received;
    int rc = 1;

    memset(&state, 0, sizeof state);
    memset(&config, 0, sizeof config);
    memset(&callbacks, 0, sizeof callbacks);
    memset(&message, 0, sizeof message);
    memset(&event, 0, sizeof event);
    callbacks.send_message = send_message;
    callbacks.route = route;
    config.max_channels = 2;
    config.max_pending_datagrams = 600;
    config.max_pending_bytes = 8192;

    runtime = flat_runtime_create(NULL);
    network = flat_virtual_net_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(runtime && network && coll && pool);
    CHECK(flat_runtime_virtual_udp_attach(runtime, network) == 0);
    udp = flat_runtime_virtual_udp_get(runtime);
    CHECK(udp != NULL);
    client = flat_tunnel_runtime_udp_client_create(udp, &config, &callbacks, &state);
    CHECK(client != NULL);
    CHECK(flat_runtime_virtual_udp_set_remote_ops(udp,
          flat_tunnel_runtime_udp_client_ops(), client) == 0);

    CHECK(flat_runtime_virtual_udp_bind(udp, "local", 0, &a, &source_a, &port) == 0);
    CHECK(flat_runtime_virtual_udp_bind(udp, "local", 0, &b, &source_b, &port) == 0);
    CHECK(flat_runtime_virtual_udp_bind(udp, "local", 0, &c, &source_c, &port) == 0);
    CHECK(flat_runtime_event_subscribe(runtime, source_a, "socket", "receive", &sub_a) == 0);
    CHECK(flat_runtime_event_subscribe(runtime, source_b, "socket", "receive", &sub_b) == 0);
    CHECK(flat_runtime_event_subscribe(runtime, source_c, "socket", "receive", &sub_c) == 0);

    /* Each virtual socket owns an independent FLT1 channel. A third socket
       is refused at the configured limit without disturbing either channel. */
    CHECK(flat_runtime_virtual_udp_send_to(udp, a, "remote-a.example", 8053, "A", 1) == 0);
    CHECK(flat_runtime_virtual_udp_send_to(udp, b, "remote-b.example", 8053, "B", 1) == 0);
    CHECK(state.binds == 2 && state.channels[0] && state.channels[1]);
    CHECK(state.channels[0] != state.channels[1]);
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 2);
    CHECK(flat_runtime_virtual_udp_send_to(udp, c, "remote-c.example", 8053, "C", 1) == 1);
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 2);

    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_UDP_BOUND;
    message.channel_id = state.channels[0];
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    message.channel_id = state.channels[1];
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_tunnel_runtime_udp_client_poll(client, 8) == 2);
    CHECK(state.datagrams == 2);
    CHECK(state.sent_channels[0] != state.sent_channels[1]);
    CHECK(((state.sent_channels[0] == state.channels[0] && state.sent_payloads[0][0] == 'A') ||
           (state.sent_channels[1] == state.channels[0] && state.sent_payloads[1][0] == 'A')));
    CHECK(((state.sent_channels[0] == state.channels[1] && state.sent_payloads[0][0] == 'B') ||
           (state.sent_channels[1] == state.channels[1] && state.sent_payloads[1][0] == 'B')));

    /* Replies are dispatched only to the socket mapped to their channel. */
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_UDP_DATAGRAM;
    message.host = (const unsigned char *)"remote.example";
    message.host_length = 14;
    message.port = 8053;
    message.channel_id = state.channels[1];
    message.data = (const unsigned char *)"b";
    message.data_length = 1;
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    message.channel_id = state.channels[0];
    message.data = (const unsigned char *)"a";
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_runtime_event_pending(runtime, sub_a) == 1);
    CHECK(flat_runtime_event_pending(runtime, sub_b) == 1);
    CHECK(flat_runtime_event_pending(runtime, sub_c) == 0);

    /* Fill A's receive queue and force one more incoming datagram into the
       adapter's retry queue. Closing A must purge only A's queued packet. */
    for (i = 1; i < FLAT_EVENT_DEFAULT_QUEUE_CAPACITY; ++i) {
        byte = (unsigned char)('A' + (i % 26u));
        message.channel_id = state.channels[0];
        message.data = &byte;
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    }
    byte = 'z';
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_tunnel_runtime_udp_client_pending_bytes(client) == 1);
    CHECK(flat_runtime_virtual_udp_close(udp, a) == 0);
    a = 0;
    CHECK(state.closes == 1);
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 1);
    CHECK(flat_tunnel_runtime_udp_client_pending_bytes(client) == 0);

    /* Late traffic for a closed channel is ignored; B remains fully usable. */
    message.channel_id = state.channels[0];
    message.data = (const unsigned char *)"x";
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_runtime_event_pending(runtime, sub_b) == 1);
    message.channel_id = state.channels[1];
    message.data = (const unsigned char *)"b2";
    message.data_length = 2;
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_runtime_event_pending(runtime, sub_b) == 2);

    /* Releasing A's channel allows C to bind. B must keep its original ID. */
    CHECK(flat_runtime_virtual_udp_send_to(udp, c, "remote-c.example", 8053, "C", 1) == 0);
    CHECK(state.binds == 3 && state.channels[2] != state.channels[1]);
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 2);
    message.type = FLAT_TUNNEL_UDP_BOUND;
    message.channel_id = state.channels[2];
    message.data = NULL;
    message.data_length = 0;
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_tunnel_runtime_udp_client_poll(client, 8) == 1);
    CHECK(state.datagrams == 3 && state.sent_channels[2] == state.channels[2]);

    message.type = FLAT_TUNNEL_UDP_DATAGRAM;
    message.channel_id = state.channels[2];
    message.data = (const unsigned char *)"c";
    message.data_length = 1;
    CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    CHECK(flat_runtime_event_pending(runtime, sub_c) == 1);
    CHECK(flat_runtime_event_next(runtime, sub_c, coll, pool, NULL, &event) == 1);
    CHECK(event_byte(coll, pool, &event, &received) == 0 && received == 'c');
    flat_value_release(coll, pool, &event);
    memset(&event, 0, sizeof event);

    /* A transport loss invalidates all FLT1 channel IDs and queued payloads,
       but the virtual UDP sockets remain alive for the next authenticated
       session. Sends fail closed until the client is explicitly restarted. */
    {
        uint32_t old_b = state.channels[1];
        uint32_t old_c = state.channels[2];
        flat_tunnel_runtime_udp_client_transport_failed(client);
        CHECK(flat_tunnel_runtime_udp_client_channels(client) == 0);
        CHECK(flat_tunnel_runtime_udp_client_pending_bytes(client) == 0);
        CHECK(flat_runtime_virtual_udp_send_to(udp, b, "remote-b.example", 8053, "offline", 7) != 0);
        CHECK(flat_tunnel_runtime_udp_client_restart(client) == 0);
        CHECK(flat_runtime_virtual_udp_send_to(udp, b, "remote-b.example", 8053, "B2", 2) == 0);
        CHECK(flat_runtime_virtual_udp_send_to(udp, c, "remote-c.example", 8053, "C2", 2) == 0);
        CHECK(state.binds == 5);
        CHECK(state.channels[3] && state.channels[4]);
        CHECK(state.channels[3] != old_b && state.channels[3] != old_c);
        CHECK(state.channels[4] != old_b && state.channels[4] != old_c);
        CHECK(state.channels[3] != state.channels[4]);
        CHECK(flat_tunnel_runtime_udp_client_channels(client) == 2);

        /* Delayed packets from the old authenticated session are discarded. */
        message.type = FLAT_TUNNEL_UDP_DATAGRAM;
        message.channel_id = old_b;
        message.data = (const unsigned char *)"stale";
        message.data_length = 5;
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
        CHECK(flat_runtime_event_pending(runtime, sub_b) == 2);

        message.type = FLAT_TUNNEL_UDP_BOUND;
        message.channel_id = state.channels[3];
        message.data = NULL;
        message.data_length = 0;
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
        message.channel_id = state.channels[4];
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
        CHECK(flat_tunnel_runtime_udp_client_poll(client, 8) == 2);
        CHECK(state.datagrams == 5);

        message.type = FLAT_TUNNEL_UDP_DATAGRAM;
        message.channel_id = state.channels[4];
        message.data = (const unsigned char *)"c2";
        message.data_length = 2;
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
        CHECK(flat_runtime_event_pending(runtime, sub_c) == 1);
    }
    CHECK(flat_runtime_virtual_udp_close(udp, b) == 0); b = 0;
    CHECK(flat_runtime_virtual_udp_close(udp, c) == 0); c = 0;
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 0);
    CHECK(state.closes == 3);
    rc = 0;
done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (runtime && sub_a) (void)flat_runtime_event_unsubscribe(runtime, sub_a);
    if (runtime && sub_b) (void)flat_runtime_event_unsubscribe(runtime, sub_b);
    if (runtime && sub_c) (void)flat_runtime_event_unsubscribe(runtime, sub_c);
    if (client) flat_tunnel_runtime_udp_client_destroy(client);
    if (runtime && a) (void)flat_runtime_virtual_udp_close(flat_runtime_virtual_udp_get(runtime), a);
    if (runtime && b) (void)flat_runtime_virtual_udp_close(flat_runtime_virtual_udp_get(runtime), b);
    if (runtime && c) (void)flat_runtime_virtual_udp_close(flat_runtime_virtual_udp_get(runtime), c);
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    if (network) (void)flat_virtual_net_destroy(network);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("tunnel-runtime-udp-reconnect-ok");
    return rc;
}
