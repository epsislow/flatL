#include "flat_tunnel_ws_gateway.h"
#include "flat_tunnel_protocol.h"

#include <stdlib.h>
#include <string.h>

struct FlatTunnelWsGateway {
    FlatTunnelWsGatewayCallbacks callbacks;
    void *context;
    size_t max_frame_bytes;
    FlatTunnelWsGatewayState state;
    FlatTunnelSession session;
};

static void gateway_error(FlatTunnelWsGateway *gateway, int code,
                          const char *message) {
    if (gateway->callbacks.on_error)
        gateway->callbacks.on_error(gateway->context, code, message);
}

static int gateway_send_frame(FlatTunnelWsGateway *gateway,
                              const FlatTunnelMessage *message) {
    unsigned char *wire;
    size_t wire_length = 0;
    int rc;
    wire = (unsigned char *)malloc(gateway->max_frame_bytes);
    if (!wire) return -1;
    rc = flat_tunnel_message_encode(message, wire, gateway->max_frame_bytes,
                                    &wire_length);
    if (rc != 0) {
        memset(wire, 0, gateway->max_frame_bytes);
        free(wire);
        return -1;
    }
    rc = gateway->callbacks.send_binary(gateway->context, wire, wire_length);
    memset(wire, 0, gateway->max_frame_bytes);
    free(wire);
    if (rc == FLAT_TUNNEL_WS_SEND_BACKPRESSURE) return rc;
    if (rc != 0) {
        gateway->state = FLAT_TUNNEL_WS_GATEWAY_FAILED;
        gateway_error(gateway, -1, "WebSocket binary send failed");
        if (gateway->callbacks.close_transport)
            gateway->callbacks.close_transport(gateway->context);
        return -1;
    }
    return 0;
}

static int gateway_fail(FlatTunnelWsGateway *gateway, int code,
                        const char *message) {
    gateway->state = FLAT_TUNNEL_WS_GATEWAY_FAILED;
    gateway_error(gateway, code, message);
    if (gateway->callbacks.close_transport)
        gateway->callbacks.close_transport(gateway->context);
    return -1;
}

FlatTunnelWsGateway *flat_tunnel_ws_gateway_create(
    const FlatTunnelWsGatewayCallbacks *callbacks, void *context,
    size_t max_frame_bytes) {
    FlatTunnelWsGateway *gateway;
    if (!callbacks || !callbacks->send_binary || !callbacks->verify_auth ||
        max_frame_bytes < FLAT_TUNNEL_HEADER_SIZE + 6u ||
        max_frame_bytes > FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_MAX_PAYLOAD)
        return NULL;
    gateway = (FlatTunnelWsGateway *)calloc(1, sizeof *gateway);
    if (!gateway) return NULL;
    gateway->callbacks = *callbacks;
    gateway->context = context;
    gateway->max_frame_bytes = max_frame_bytes;
    gateway->state = FLAT_TUNNEL_WS_GATEWAY_NEW;
    flat_tunnel_session_init(&gateway->session);
    return gateway;
}

void flat_tunnel_ws_gateway_destroy(FlatTunnelWsGateway *gateway) {
    if (!gateway) return;
    memset(&gateway->session, 0, sizeof gateway->session);
    free(gateway);
}

int flat_tunnel_ws_gateway_receive(FlatTunnelWsGateway *gateway,
                                   int websocket_opcode,
                                   const unsigned char *data, size_t length) {
    FlatTunnelFrame frame;
    FlatTunnelMessage message, response;
    if (!gateway || (!data && length)) return -1;
    if (gateway->state == FLAT_TUNNEL_WS_GATEWAY_CLOSED ||
        gateway->state == FLAT_TUNNEL_WS_GATEWAY_FAILED) return -1;
    if (websocket_opcode != 2 || length < FLAT_TUNNEL_HEADER_SIZE ||
        length > gateway->max_frame_bytes ||
        flat_tunnel_frame_decode(data, length, &frame) != 0 ||
        flat_tunnel_message_decode(&frame, &message) != 0)
        return gateway_fail(gateway, -2,
                            "invalid or non-binary FLT1 WebSocket message");

    memset(&response, 0, sizeof response);
    if (gateway->state == FLAT_TUNNEL_WS_GATEWAY_NEW) {
        if (message.type != FLAT_TUNNEL_HELLO ||
            flat_tunnel_session_accept_hello(&gateway->session, &frame) !=
                FLAT_TUNNEL_SESSION_OK)
            return gateway_fail(gateway, -2, "invalid FLT1 HELLO");
        response.type = FLAT_TUNNEL_HELLO_ACK;
        response.selected_version = gateway->session.negotiated_version;
        if (gateway_send_frame(gateway, &response) != 0) return -1;
        gateway->state = FLAT_TUNNEL_WS_GATEWAY_VERSION_NEGOTIATED;
        return 0;
    }
    if (gateway->state == FLAT_TUNNEL_WS_GATEWAY_VERSION_NEGOTIATED) {
        int auth_rc;
        if (message.type != FLAT_TUNNEL_AUTH)
            return gateway_fail(gateway, -2, "expected FLT1 AUTH after HELLO");
        auth_rc = flat_tunnel_session_accept_auth(&gateway->session, &frame,
                    gateway->callbacks.verify_auth, gateway->context);
        if (auth_rc == FLAT_TUNNEL_SESSION_OK) {
            response.type = FLAT_TUNNEL_AUTH_OK;
            if (gateway_send_frame(gateway, &response) != 0) return -1;
            gateway->state = FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED;
            return 0;
        }
        if (auth_rc == FLAT_TUNNEL_SESSION_AUTH_REJECTED) {
            static const unsigned char denied[] = "authentication rejected";
            response.type = FLAT_TUNNEL_AUTH_ERROR;
            response.status = 1;
            response.error = denied;
            response.error_length = (uint16_t)(sizeof denied - 1u);
            if (gateway_send_frame(gateway, &response) != 0) return -1;
            gateway->state = FLAT_TUNNEL_WS_GATEWAY_FAILED;
            gateway_error(gateway, FLAT_TUNNEL_SESSION_AUTH_REJECTED,
                          "authentication rejected");
            if (gateway->callbacks.close_transport)
                gateway->callbacks.close_transport(gateway->context);
            return -1;
        }
        return gateway_fail(gateway, -2, "invalid FLT1 AUTH payload");
    }
    if (gateway->state != FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED)
        return gateway_fail(gateway, -2, "unexpected FLT1 gateway state");

    /* Client-created channels occupy the low half of the ID space. The high
     * half is reserved for relay-assigned TCP_ACCEPTED peer channels. */
    if ((message.type == FLAT_TUNNEL_TCP_OPEN ||
         message.type == FLAT_TUNNEL_TCP_LISTEN ||
         message.type == FLAT_TUNNEL_UDP_BIND) &&
        (message.channel_id & 0x80000000u))
        return gateway_fail(gateway, -2, "client channel ID uses relay-reserved range");
    if (message.type == FLAT_TUNNEL_PING) {
        response = message;
        response.type = FLAT_TUNNEL_PONG;
        return gateway_send_frame(gateway, &response);
    }
    if (message.type == FLAT_TUNNEL_HELLO ||
        message.type == FLAT_TUNNEL_HELLO_ACK ||
        message.type == FLAT_TUNNEL_AUTH ||
        message.type == FLAT_TUNNEL_AUTH_OK ||
        message.type == FLAT_TUNNEL_AUTH_ERROR ||
        message.type == FLAT_TUNNEL_PONG)
        return gateway_fail(gateway, -2,
                            "unexpected FLT1 control message after authentication");
    if (gateway->callbacks.on_message_result) {
        int callback_rc = gateway->callbacks.on_message_result(
            gateway->context, &message);
        if (callback_rc == FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE)
            return FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE;
        if (callback_rc != 0)
            return gateway_fail(gateway, -3, "application rejected FLT1 message");
    } else if (gateway->callbacks.on_message) {
        gateway->callbacks.on_message(gateway->context, &message);
    }
    return 0;
}

int flat_tunnel_ws_gateway_send(FlatTunnelWsGateway *gateway,
                                const FlatTunnelMessage *message) {
    if (!gateway || !message) return -1;
    if (gateway->state != FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED) return -1;
    if (message->type == FLAT_TUNNEL_HELLO ||
        message->type == FLAT_TUNNEL_HELLO_ACK ||
        message->type == FLAT_TUNNEL_AUTH ||
        message->type == FLAT_TUNNEL_AUTH_OK ||
        message->type == FLAT_TUNNEL_AUTH_ERROR ||
        message->type == FLAT_TUNNEL_PING ||
        message->type == FLAT_TUNNEL_PONG) return -1;
    return gateway_send_frame(gateway, message);
}

void flat_tunnel_ws_gateway_transport_closed(FlatTunnelWsGateway *gateway) {
    if (!gateway || gateway->state == FLAT_TUNNEL_WS_GATEWAY_CLOSED) return;
    gateway->state = FLAT_TUNNEL_WS_GATEWAY_CLOSED;
    if (gateway->session.state != FLAT_TUNNEL_SESSION_CLOSED) {
        if (gateway->session.state != FLAT_TUNNEL_SESSION_CLOSING)
            (void)flat_tunnel_session_begin_close(&gateway->session);
        (void)flat_tunnel_session_finish_close(&gateway->session);
    }
}

FlatTunnelWsGatewayState flat_tunnel_ws_gateway_state(
    const FlatTunnelWsGateway *gateway) {
    return gateway ? gateway->state : FLAT_TUNNEL_WS_GATEWAY_CLOSED;
}
