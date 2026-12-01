#include "flat_tunnel_ws_native.h"
#include "flat_ws_server_transport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlatTunnelWsNativeClient {
    FlatWsConnection *connection;
    FlatTunnelWsAdapter *adapter;
    long io_timeout_ms;
    size_t max_frame_bytes;
    FlatTunnelWsAdapterCallbacks user_callbacks;
    void *user_context;
};

struct FlatTunnelWsNativePeer {
    intptr_t descriptor;
    FlatTunnelWsGateway *gateway;
    size_t max_frame_bytes;
    FlatTunnelWsGatewayCallbacks user_callbacks;
    void *user_context;
    unsigned char *pending_message;
    size_t pending_message_length;
    int pending_message_opcode;
};

static void native_error(char *dst, size_t cap, const char *message) {
    if (dst && cap) snprintf(dst, cap, "%s", message ? message : "native tunnel WebSocket error");
}

static void client_on_ready(void *context) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (client->user_callbacks.on_ready)
        client->user_callbacks.on_ready(client->user_context);
}
static void client_on_message(void *context, const FlatTunnelMessage *message) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (client->user_callbacks.on_message)
        client->user_callbacks.on_message(client->user_context, message);
}
static void client_on_error(void *context, int code, const char *message) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (client->user_callbacks.on_error)
        client->user_callbacks.on_error(client->user_context, code, message);
}
static void client_on_closed(void *context) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (client->user_callbacks.on_closed)
        client->user_callbacks.on_closed(client->user_context);
}
static void client_on_pong(void *context, uint64_t nonce) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (client->user_callbacks.on_pong)
        client->user_callbacks.on_pong(client->user_context, nonce);
}

static int client_send_binary(void *context, const unsigned char *data, size_t length) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    char error[192];
    if (!client || !client->connection) return -1;
    return flat_ws_send(client->connection, FLAT_WS_BINARY, data, length,
                        client->io_timeout_ms, error, sizeof error);
}

static void client_close_transport(void *context) {
    FlatTunnelWsNativeClient *client = (FlatTunnelWsNativeClient *)context;
    if (!client || !client->connection) return;
    flat_ws_close(client->connection, 100);
    client->connection = NULL;
}

int flat_tunnel_ws_native_client_connect(
    const char *url, const unsigned char *token, size_t token_length,
    long connect_timeout_ms, long io_timeout_ms, size_t max_frame_bytes,
    const FlatTunnelWsAdapterCallbacks *callbacks, void *callback_context,
    FlatTunnelWsNativeClient **out_client, char *error, size_t error_capacity) {
    FlatTunnelWsNativeClient *client;
    FlatTunnelWsAdapterCallbacks adapter_callbacks;
    int rc;
    if (out_client) *out_client = NULL;
    if (!url || !token || token_length == 0 || !callbacks || !out_client ||
        connect_timeout_ms <= 0 || max_frame_bytes == 0) {
        native_error(error, error_capacity, "invalid native tunnel client arguments");
        return -1;
    }
    client = (FlatTunnelWsNativeClient *)calloc(1, sizeof *client);
    if (!client) { native_error(error, error_capacity, "out of memory"); return -1; }
    client->io_timeout_ms = io_timeout_ms > 0 ? io_timeout_ms : 5000;
    client->max_frame_bytes = max_frame_bytes;
    client->user_callbacks = *callbacks;
    client->user_context = callback_context;
    if (flat_ws_prepare() != 0 ||
        flat_ws_connect(url, connect_timeout_ms, &client->connection,
                        error, error_capacity) != 0) {
        free(client);
        return -1;
    }
    memset(&adapter_callbacks, 0, sizeof adapter_callbacks);
    adapter_callbacks.send_binary = client_send_binary;
    adapter_callbacks.close_transport = client_close_transport;
    adapter_callbacks.on_ready = client_on_ready;
    adapter_callbacks.on_message = client_on_message;
    adapter_callbacks.on_error = client_on_error;
    adapter_callbacks.on_closed = client_on_closed;
    adapter_callbacks.on_pong = client_on_pong;
    client->adapter = flat_tunnel_ws_adapter_create(&adapter_callbacks, client,
                                                    max_frame_bytes);
    if (!client->adapter) {
        client_close_transport(client);
        free(client);
        native_error(error, error_capacity, "unable to create FLT1 WebSocket adapter");
        return -1;
    }
    rc = flat_tunnel_ws_adapter_start(client->adapter, token, token_length);
    if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) {
        flat_tunnel_ws_adapter_destroy(client->adapter);
        client->adapter = NULL;
        client_close_transport(client);
        free(client);
        native_error(error, error_capacity, "unable to start FLT1 handshake");
        return -1;
    }
    *out_client = client;
    if (error && error_capacity) error[0] = '\0';
    return 0;
}

int flat_tunnel_ws_native_client_poll(FlatTunnelWsNativeClient *client,
                                      long timeout_ms, char *error,
                                      size_t error_capacity) {
    FlatWsMessage message;
    int rc;
    if (!client || !client->adapter || !client->connection || timeout_ms <= 0) {
        native_error(error, error_capacity, "invalid native tunnel client poll");
        return -1;
    }
    memset(&message, 0, sizeof message);
    rc = flat_ws_receive(client->connection, timeout_ms,
                         client->max_frame_bytes, &message, error, error_capacity);
    if (rc == 1) return 1;
    if (rc < 0) {
        flat_tunnel_ws_adapter_transport_error(client->adapter,
            error && error_capacity && error[0] ? error : "WebSocket receive failed");
        client->connection = NULL; /* adapter's failure callback closes it */
        return -1;
    }
    if (message.opcode == FLAT_WS_CLOSE) {
        flat_ws_message_free(&message);
        flat_tunnel_ws_adapter_transport_closed(client->adapter);
        if (client->connection) {
            flat_ws_close(client->connection, 100);
            client->connection = NULL;
        }
        return 2;
    }
    if (message.opcode == FLAT_WS_PING) {
        char send_error[192];
        rc = flat_ws_send(client->connection, FLAT_WS_PONG,
                          message.data, message.length, client->io_timeout_ms,
                          send_error, sizeof send_error);
        flat_ws_message_free(&message);
        if (rc != 0) {
            flat_tunnel_ws_adapter_transport_error(client->adapter, send_error);
            client->connection = NULL;
            native_error(error, error_capacity, send_error);
            return -1;
        }
        return 0;
    }
    if (message.opcode == FLAT_WS_PONG) {
        flat_ws_message_free(&message);
        return 0;
    }
    rc = flat_tunnel_ws_adapter_receive(client->adapter, (int)message.opcode,
                                        message.data, message.length);
    flat_ws_message_free(&message);
    if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) {
        if (!client->connection) return -1;
        native_error(error, error_capacity, "FLT1 client adapter rejected WebSocket message");
        return -1;
    }
    return 0;
}

int flat_tunnel_ws_native_client_send(FlatTunnelWsNativeClient *client,
                                      const FlatTunnelMessage *message) {
    if (!client || !client->adapter || !client->connection) return -1;
    return flat_tunnel_ws_adapter_send(client->adapter, message);
}

int flat_tunnel_ws_native_client_ping(FlatTunnelWsNativeClient *client,
                                      uint64_t nonce) {
    if (!client || !client->adapter || !client->connection) return -1;
    return flat_tunnel_ws_adapter_ping(client->adapter, nonce);
}

int flat_tunnel_ws_native_client_close(FlatTunnelWsNativeClient *client) {
    int rc;
    if (!client || !client->adapter) return -1;
    rc = flat_tunnel_ws_adapter_close(client->adapter);
    if (rc == FLAT_TUNNEL_WS_ADAPTER_OK)
        flat_tunnel_ws_adapter_transport_closed(client->adapter);
    return rc;
}

FlatTunnelWsAdapterState flat_tunnel_ws_native_client_state(
    const FlatTunnelWsNativeClient *client) {
    return client && client->adapter ? flat_tunnel_ws_adapter_state(client->adapter) :
                                      FLAT_TUNNEL_WS_ADAPTER_CLOSED;
}

void flat_tunnel_ws_native_client_destroy(FlatTunnelWsNativeClient *client) {
    if (!client) return;
    if (client->adapter) flat_tunnel_ws_adapter_destroy(client->adapter);
    client->adapter = NULL;
    if (client->connection) client_close_transport(client);
    memset(client, 0, sizeof *client);
    free(client);
}

static int peer_verify_auth(const unsigned char *token, size_t token_length, void *context) {
    FlatTunnelWsNativePeer *peer = (FlatTunnelWsNativePeer *)context;
    return peer->user_callbacks.verify_auth(token, token_length, peer->user_context);
}
static int peer_on_message_result(void *context, const FlatTunnelMessage *message) {
    FlatTunnelWsNativePeer *peer = (FlatTunnelWsNativePeer *)context;
    if (peer->user_callbacks.on_message_result)
        return peer->user_callbacks.on_message_result(peer->user_context, message);
    if (peer->user_callbacks.on_message)
        peer->user_callbacks.on_message(peer->user_context, message);
    return 0;
}
static void peer_on_error(void *context, int code, const char *message) {
    FlatTunnelWsNativePeer *peer = (FlatTunnelWsNativePeer *)context;
    if (peer->user_callbacks.on_error)
        peer->user_callbacks.on_error(peer->user_context, code, message);
}

static int peer_send_binary(void *context, const unsigned char *data, size_t length) {
    FlatTunnelWsNativePeer *peer = (FlatTunnelWsNativePeer *)context;
    char error[192];
    if (!peer || peer->descriptor < 0) return -1;
    return flat_ws_server_peer_send(peer->descriptor, FLAT_WS_SERVER_BINARY,
                                    data, (unsigned long)length,
                                    error, sizeof error);
}

static void peer_close_transport(void *context) {
    FlatTunnelWsNativePeer *peer = (FlatTunnelWsNativePeer *)context;
    if (!peer || peer->descriptor < 0) return;
    flat_ws_server_peer_close(peer->descriptor);
    peer->descriptor = (intptr_t)-1;
}

FlatTunnelWsNativePeer *flat_tunnel_ws_native_peer_create(
    intptr_t upgraded_peer, size_t max_frame_bytes,
    const FlatTunnelWsGatewayCallbacks *callbacks, void *callback_context) {
    FlatTunnelWsNativePeer *peer;
    FlatTunnelWsGatewayCallbacks gateway_callbacks;
    if (upgraded_peer < 0 || !callbacks || !callbacks->verify_auth ||
        max_frame_bytes == 0) return NULL;
    peer = (FlatTunnelWsNativePeer *)calloc(1, sizeof *peer);
    if (!peer) return NULL;
    peer->descriptor = upgraded_peer;
    peer->max_frame_bytes = max_frame_bytes;
    peer->user_callbacks = *callbacks;
    peer->user_context = callback_context;
    memset(&gateway_callbacks, 0, sizeof gateway_callbacks);
    gateway_callbacks.send_binary = peer_send_binary;
    gateway_callbacks.close_transport = peer_close_transport;
    gateway_callbacks.verify_auth = peer_verify_auth;
    gateway_callbacks.on_message_result = peer_on_message_result;
    gateway_callbacks.on_error = peer_on_error;
    peer->gateway = flat_tunnel_ws_gateway_create(&gateway_callbacks, peer,
                                                  max_frame_bytes);
    if (!peer->gateway) {
        peer->descriptor = (intptr_t)-1; /* ownership transfers only on success */
        free(peer);
        return NULL;
    }
    return peer;
}

int flat_tunnel_ws_native_peer_poll(FlatTunnelWsNativePeer *peer,
                                    long timeout_ms, char *error,
                                    size_t error_capacity) {
    FlatWsServerMessage message;
    int rc;
    if (!peer || !peer->gateway || peer->descriptor < 0 || timeout_ms < -1) {
        native_error(error, error_capacity, "invalid native tunnel peer poll");
        return -1;
    }
    if (peer->pending_message) {
        rc = flat_tunnel_ws_gateway_receive(peer->gateway,
            peer->pending_message_opcode, peer->pending_message,
            peer->pending_message_length);
        if (rc == FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE) return 0;
        if (rc != 0) return -1;
        free(peer->pending_message);
        peer->pending_message = NULL;
        peer->pending_message_length = 0;
        peer->pending_message_opcode = 0;
        return 0;
    }
    memset(&message, 0, sizeof message);
    rc = flat_ws_server_peer_receive(peer->descriptor, timeout_ms,
        (unsigned long)peer->max_frame_bytes, &message, error, (unsigned long)error_capacity);
    if (rc == 1) return 1;
    if (rc == 2) {
        flat_ws_server_message_free(&message);
        flat_tunnel_ws_gateway_transport_closed(peer->gateway);
        peer_close_transport(peer);
        return 2;
    }
    if (rc < 0) {
        flat_tunnel_ws_gateway_transport_closed(peer->gateway);
        peer_close_transport(peer);
        return -1;
    }
    rc = flat_tunnel_ws_gateway_receive(peer->gateway, (int)message.opcode,
                                        message.data, (size_t)message.length);
    if (rc == FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE) {
        peer->pending_message = (unsigned char *)malloc(message.length ?
            (size_t)message.length : 1u);
        if (!peer->pending_message) {
            flat_ws_server_message_free(&message);
            native_error(error, error_capacity, "unable to retain backpressured WebSocket message");
            return -1;
        }
        if (message.length)
            memcpy(peer->pending_message, message.data, (size_t)message.length);
        peer->pending_message_length = (size_t)message.length;
        peer->pending_message_opcode = (int)message.opcode;
        flat_ws_server_message_free(&message);
        return 0;
    }
    flat_ws_server_message_free(&message);
    if (rc != 0) {
        if (peer->descriptor < 0) return -1;
        native_error(error, error_capacity, "FLT1 gateway rejected WebSocket message");
        return -1;
    }
    return 0;
}

int flat_tunnel_ws_native_peer_send(FlatTunnelWsNativePeer *peer,
                                    const FlatTunnelMessage *message) {
    if (!peer || !peer->gateway || peer->descriptor < 0) return -1;
    return flat_tunnel_ws_gateway_send(peer->gateway, message);
}

FlatTunnelWsGatewayState flat_tunnel_ws_native_peer_state(
    const FlatTunnelWsNativePeer *peer) {
    return peer && peer->gateway ? flat_tunnel_ws_gateway_state(peer->gateway) :
                                   FLAT_TUNNEL_WS_GATEWAY_CLOSED;
}

void flat_tunnel_ws_native_peer_close(FlatTunnelWsNativePeer *peer) {
    if (!peer) return;
    if (peer->gateway) flat_tunnel_ws_gateway_transport_closed(peer->gateway);
    peer_close_transport(peer);
}

void flat_tunnel_ws_native_peer_destroy(FlatTunnelWsNativePeer *peer) {
    if (!peer) return;
    if (peer->gateway) flat_tunnel_ws_gateway_destroy(peer->gateway);
    peer->gateway = NULL;
    free(peer->pending_message);
    peer->pending_message = NULL;
    peer_close_transport(peer);
    free(peer);
}
