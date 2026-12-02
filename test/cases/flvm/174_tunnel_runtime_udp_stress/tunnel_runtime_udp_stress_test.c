#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_tunnel_runtime_udp_client.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define SOCKETS 8u
#define DATAGRAMS 64u
#define PAYLOAD_SIZE 4u
#define TOTAL (SOCKETS * DATAGRAMS)
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "udp stress failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)

typedef struct State {
    uint32_t channels[SOCKETS];
    unsigned binds, closes, datagrams;
} State;

static int route(void *ctx, const char *host, uint16_t port) {
    (void)ctx;
    return strcmp(host, "stress.example") == 0 && port == 8053 ? 1 : 0;
}
static int send_message(void *ctx, const FlatTunnelMessage *m) {
    State *s = (State *)ctx;
    if (m->type == FLAT_TUNNEL_UDP_BIND) {
        if (s->binds < SOCKETS) s->channels[s->binds] = m->channel_id;
        ++s->binds;
    } else if (m->type == FLAT_TUNNEL_UDP_DATAGRAM) {
        ++s->datagrams;
    } else if (m->type == FLAT_TUNNEL_UDP_CLOSE) {
        ++s->closes;
    }
    return 0;
}
static void make_payload(unsigned socket_index, unsigned sequence, unsigned char out[PAYLOAD_SIZE]) {
    out[0] = (unsigned char)socket_index;
    out[1] = (unsigned char)(sequence >> 8);
    out[2] = (unsigned char)sequence;
    out[3] = (unsigned char)(out[0] ^ out[1] ^ out[2] ^ 0xA5u);
}
static int read_payload(FlatCollectionPool *coll, FlatStringPool *pool,
                        const FlatValue *event, unsigned char out[PAYLOAD_SIZE]) {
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
    }
    if (!data || length != PAYLOAD_SIZE) goto done;
    memcpy(out, data, PAYLOAD_SIZE);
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
    FlatEventSubscriptionId subscriptions[SOCKETS] = {0};
    uint64_t sockets[SOCKETS] = {0}, sources[SOCKETS] = {0};
    uint16_t port = 0;
    State state;
    FlatTunnelMessage message;
    FlatValue event;
    unsigned char payload[PAYLOAD_SIZE], received[PAYLOAD_SIZE];
    unsigned i, j;
    int rc = 1;

    memset(&state, 0, sizeof state);
    memset(&config, 0, sizeof config);
    memset(&callbacks, 0, sizeof callbacks);
    memset(&message, 0, sizeof message);
    memset(&event, 0, sizeof event);
    callbacks.send_message = send_message;
    callbacks.route = route;
    config.max_channels = SOCKETS;
    config.max_pending_datagrams = TOTAL + 16u;
    config.max_pending_bytes = 1024u * 1024u;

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

    /* Create the full fan-out before sending, so every socket is live together. */
    for (i = 0; i < SOCKETS; ++i) {
        CHECK(flat_runtime_virtual_udp_bind(udp, "local", 0, &sockets[i], &sources[i], &port) == 0);
        CHECK(flat_runtime_event_subscribe(runtime, sources[i], "socket", "receive", &subscriptions[i]) == 0);
        make_payload(i, 0, payload);
        CHECK(flat_runtime_virtual_udp_send_to(udp, sockets[i], "stress.example", 8053, payload, sizeof payload) == 0);
    }
    CHECK(state.binds == SOCKETS);
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == SOCKETS);
    for (i = 0; i < SOCKETS; ++i) {
        CHECK(state.channels[i] != 0);
        for (j = 0; j < i; ++j) CHECK(state.channels[i] != state.channels[j]);
        memset(&message, 0, sizeof message);
        message.type = FLAT_TUNNEL_UDP_BOUND;
        message.channel_id = state.channels[i];
        CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
    }

    /* Queue 512 outbound datagrams across eight independently bound channels. */
    for (i = 0; i < SOCKETS; ++i) {
        for (j = 1; j < DATAGRAMS; ++j) {
            make_payload(i, j, payload);
            CHECK(flat_runtime_virtual_udp_send_to(udp, sockets[i], "stress.example", 8053,
                                                    payload, sizeof payload) == 0);
        }
    }
    while (flat_tunnel_runtime_udp_client_pending_bytes(client) != 0) {
        CHECK(flat_tunnel_runtime_udp_client_poll(client, 37) > 0);
    }
    CHECK(state.datagrams == TOTAL);

    /* Deliver an interleaved inbound burst and prove per-socket order/isolation. */
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_UDP_DATAGRAM;
    message.host = (const unsigned char *)"stress.example";
    message.host_length = 14;
    message.port = 8053;
    for (j = 0; j < DATAGRAMS; ++j) {
        for (i = 0; i < SOCKETS; ++i) {
            make_payload(i, j, payload);
            message.channel_id = state.channels[i];
            message.data = payload;
            message.data_length = sizeof payload;
            CHECK(flat_tunnel_runtime_udp_client_message(client, &message) == 0);
        }
    }
    for (i = 0; i < SOCKETS; ++i) {
        CHECK(flat_runtime_event_pending(runtime, subscriptions[i]) == DATAGRAMS);
        for (j = 0; j < DATAGRAMS; ++j) {
            CHECK(flat_runtime_event_next(runtime, subscriptions[i], coll, pool, NULL, &event) == 1);
            CHECK(read_payload(coll, pool, &event, received) == 0);
            make_payload(i, j, payload);
            CHECK(memcmp(received, payload, PAYLOAD_SIZE) == 0);
            flat_value_release(coll, pool, &event);
            memset(&event, 0, sizeof event);
        }
        CHECK(flat_runtime_event_pending(runtime, subscriptions[i]) == 0);
    }
    CHECK(flat_tunnel_runtime_udp_client_pending_bytes(client) == 0);

    /* Close alternating sockets first; the remaining channels must survive. */
    for (i = 0; i < SOCKETS; i += 2) {
        CHECK(flat_runtime_virtual_udp_close(udp, sockets[i]) == 0);
        sockets[i] = 0;
    }
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == SOCKETS / 2u);
    for (i = 1; i < SOCKETS; i += 2) {
        make_payload(i, DATAGRAMS, payload);
        CHECK(flat_runtime_virtual_udp_send_to(udp, sockets[i], "stress.example", 8053,
                                                payload, sizeof payload) == 0);
    }
    CHECK(flat_tunnel_runtime_udp_client_poll(client, 32) == SOCKETS / 2u);
    CHECK(state.datagrams == TOTAL + SOCKETS / 2u);
    for (i = 1; i < SOCKETS; i += 2) {
        CHECK(flat_runtime_virtual_udp_close(udp, sockets[i]) == 0);
        sockets[i] = 0;
    }
    CHECK(flat_tunnel_runtime_udp_client_channels(client) == 0);
    CHECK(state.closes == SOCKETS);
    rc = 0;

done:
    if (event.tag && coll && pool) flat_value_release(coll, pool, &event);
    if (runtime) {
        for (i = 0; i < SOCKETS; ++i) {
            if (subscriptions[i]) (void)flat_runtime_event_unsubscribe(runtime, subscriptions[i]);
            if (sockets[i]) (void)flat_runtime_virtual_udp_close(flat_runtime_virtual_udp_get(runtime), sockets[i]);
        }
    }
    if (client) flat_tunnel_runtime_udp_client_destroy(client);
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    if (network) (void)flat_virtual_net_destroy(network);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (!rc) puts("tunnel-runtime-udp-stress-ok");
    return rc;
}
