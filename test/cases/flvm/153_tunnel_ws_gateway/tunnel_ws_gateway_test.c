#include "flat_tunnel_ws_adapter.h"
#include "flat_tunnel_ws_gateway.h"
#include "flat_tunnel_protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return -1; } } while (0)
#define QUEUE_CAP 16
#define FRAME_CAP 512

typedef struct Packet { unsigned char data[FRAME_CAP]; size_t length; } Packet;
typedef struct Link {
    Packet to_gateway[QUEUE_CAP]; size_t gateway_head, gateway_count;
    Packet to_client[QUEUE_CAP]; size_t client_head, client_count;
    int client_ready, client_closed, client_errors;
    int gateway_closed, gateway_messages, gateway_errors;
    int client_messages;
    int gateway_message_attempts;
    int force_message_backpressure;
    int pong_count;
    uint8_t last_type;
    const char *expected_token;
} Link;

static int enqueue(Packet *queue, size_t *head, size_t *count,
                   const unsigned char *data, size_t length) {
    size_t tail;
    if (*count >= QUEUE_CAP || length > FRAME_CAP) return -1;
    tail = (*head + *count) % QUEUE_CAP;
    memcpy(queue[tail].data, data, length);
    queue[tail].length = length;
    ++*count;
    return 0;
}
static int client_send(void *ctx, const unsigned char *data, size_t length) {
    Link *l = (Link *)ctx;
    return enqueue(l->to_gateway, &l->gateway_head, &l->gateway_count, data, length);
}
static int gateway_send(void *ctx, const unsigned char *data, size_t length) {
    Link *l = (Link *)ctx;
    return enqueue(l->to_client, &l->client_head, &l->client_count, data, length);
}
static void client_close(void *ctx) { ((Link *)ctx)->client_closed++; }
static void gateway_close(void *ctx) { ((Link *)ctx)->gateway_closed++; }
static void client_ready(void *ctx) { ((Link *)ctx)->client_ready++; }
static void client_message(void *ctx, const FlatTunnelMessage *message) {
    Link *l = (Link *)ctx; if (message->type == FLAT_TUNNEL_TCP_OPENED) l->client_messages++;
}
static void client_error(void *ctx, int code, const char *message) {
    Link *l = (Link *)ctx; (void)code; (void)message; l->client_errors++;
}
static void gateway_error(void *ctx, int code, const char *message) {
    Link *l = (Link *)ctx; (void)code; (void)message; l->gateway_errors++;
}
static void client_pong(void *ctx, uint64_t nonce) {
    Link *l = (Link *)ctx; if (nonce == 991) l->pong_count++;
}
static int gateway_message_result(void *ctx, const FlatTunnelMessage *message) {
    Link *l = (Link *)ctx;
    l->gateway_message_attempts++;
    if (l->force_message_backpressure) {
        l->force_message_backpressure = 0;
        return FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE;
    }
    l->gateway_messages++; l->last_type = message->type;
    return 0;
}
static int verify_auth(const unsigned char *token, size_t length, void *ctx) {
    Link *l = (Link *)ctx;
    size_t expected = strlen(l->expected_token);
    return flat_tunnel_constant_time_equal(token, length,
        (const unsigned char *)l->expected_token, expected);
}

static int pump(Link *link, FlatTunnelWsAdapter *client,
                FlatTunnelWsGateway *gateway) {
    unsigned rounds = 0;
    while ((link->gateway_count || link->client_count) && rounds++ < 64) {
        if (link->gateway_count) {
            Packet *p = &link->to_gateway[link->gateway_head];
            int rc = flat_tunnel_ws_gateway_receive(gateway, 2, p->data, p->length);
            link->gateway_head = (link->gateway_head + 1) % QUEUE_CAP;
            --link->gateway_count;
            if (rc != 0 && flat_tunnel_ws_gateway_state(gateway) != FLAT_TUNNEL_WS_GATEWAY_FAILED)
                return -1;
        }
        if (link->client_count) {
            Packet *p = &link->to_client[link->client_head];
            int rc = flat_tunnel_ws_adapter_receive(client, 2, p->data, p->length);
            link->client_head = (link->client_head + 1) % QUEUE_CAP;
            --link->client_count;
            if (rc != FLAT_TUNNEL_WS_ADAPTER_OK &&
                flat_tunnel_ws_adapter_state(client) != FLAT_TUNNEL_WS_ADAPTER_FAILED)
                return -1;
        }
    }
    return rounds >= 64 ? -1 : 0;
}

static int run_pair(const char *token, const char *expected, int should_auth) {
    Link link;
    FlatTunnelWsAdapterCallbacks cc;
    FlatTunnelWsGatewayCallbacks gc;
    FlatTunnelWsAdapter *client;
    FlatTunnelWsGateway *gateway;
    FlatTunnelMessage message;
    memset(&link, 0, sizeof link);
    link.expected_token = expected;
    memset(&cc, 0, sizeof cc);
    cc.send_binary = client_send; cc.close_transport = client_close;
    cc.on_ready = client_ready; cc.on_error = client_error; cc.on_pong = client_pong;
    cc.on_message = client_message;
    memset(&gc, 0, sizeof gc);
    gc.send_binary = gateway_send; gc.close_transport = gateway_close;
    gc.verify_auth = verify_auth; gc.on_message_result = gateway_message_result; gc.on_error = gateway_error;
    client = flat_tunnel_ws_adapter_create(&cc, &link, FRAME_CAP);
    gateway = flat_tunnel_ws_gateway_create(&gc, &link, FRAME_CAP);
    CHECK(client && gateway);
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_OPEN;
    message.channel_id = 7;
    message.host = (const unsigned char *)"example.test";
    message.host_length = 12;
    message.port = 443;
    CHECK(flat_tunnel_ws_gateway_send(gateway, &message) == -1);
    CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_NEW);
    CHECK(flat_tunnel_ws_adapter_start(client, (const unsigned char *)token,
                                       strlen(token)) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(pump(&link, client, gateway) == 0);
    if (!should_auth) {
        CHECK(flat_tunnel_ws_adapter_state(client) == FLAT_TUNNEL_WS_ADAPTER_FAILED);
        CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_FAILED);
        CHECK(link.client_errors == 1 && link.gateway_errors == 1 && link.gateway_closed == 1);
        flat_tunnel_ws_adapter_destroy(client);
        flat_tunnel_ws_gateway_destroy(gateway);
        return 0;
    }
    CHECK(link.client_ready == 1);
    CHECK(flat_tunnel_ws_adapter_state(client) == FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED);
    CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED);

    CHECK(flat_tunnel_ws_adapter_ping(client, 991) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(pump(&link, client, gateway) == 0);
    CHECK(link.pong_count == 1);

    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_OPEN;
    message.channel_id = 7;
    message.host = (const unsigned char *)"example.test";
    message.host_length = 12;
    message.port = 443;
    CHECK(flat_tunnel_ws_adapter_send(client, &message) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(link.gateway_count == 1);
    link.force_message_backpressure = 1;
    {
        Packet *pending = &link.to_gateway[link.gateway_head];
        CHECK(flat_tunnel_ws_gateway_receive(gateway, 2, pending->data,
                                             pending->length) ==
              FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE);
        CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED);
        CHECK(link.gateway_message_attempts == 1 && link.gateway_messages == 0);
        /* The host retains and retries the same complete WebSocket message. */
        CHECK(flat_tunnel_ws_gateway_receive(gateway, 2, pending->data,
                                             pending->length) == 0);
        CHECK(link.gateway_message_attempts == 2 && link.gateway_messages == 1);
        link.gateway_head = (link.gateway_head + 1) % QUEUE_CAP;
        --link.gateway_count;
    }
    CHECK(link.gateway_messages == 1 && link.last_type == FLAT_TUNNEL_TCP_OPEN);

    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_OPENED;
    message.channel_id = 7;
    message.port = 50001;
    CHECK(flat_tunnel_ws_gateway_send(gateway, &message) == 0);
    CHECK(pump(&link, client, gateway) == 0);
    CHECK(link.client_messages == 1);

    /* Relay-assigned accepted-channel IDs are not valid for client-created
     * listener/open operations. */
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_LISTEN;
    message.channel_id = 0x80000000u;
    message.host = (const unsigned char *)"127.0.0.1";
    message.host_length = 9;
    message.port = 0;
    message.backlog = 8;
    CHECK(flat_tunnel_ws_adapter_send(client, &message) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(pump(&link, client, gateway) == 0);
    CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_FAILED);
    flat_tunnel_ws_gateway_transport_closed(gateway);
    flat_tunnel_ws_adapter_transport_closed(client);
    CHECK(flat_tunnel_ws_gateway_state(gateway) == FLAT_TUNNEL_WS_GATEWAY_CLOSED);
    CHECK(flat_tunnel_ws_adapter_state(client) == FLAT_TUNNEL_WS_ADAPTER_CLOSED);
    flat_tunnel_ws_adapter_destroy(client);
    flat_tunnel_ws_gateway_destroy(gateway);
    return 0;
}

int main(void) {
    CHECK(run_pair("valid-token", "valid-token", 1) == 0);
    CHECK(run_pair("wrong-token", "valid-token", 0) == 0);
    puts("tunnel-ws-gateway-ok");
    return 0;
}
