#include "flat_tunnel_ws_adapter.h"
#include "flat_tunnel_protocol.h"
#include "flat_tunnel_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlatTunnelWsAdapter {
    FlatTunnelWsAdapterCallbacks callbacks;
    void *context;
    size_t max_frame_bytes;
    FlatTunnelWsAdapterState state;
    int terminal_notified;
    unsigned char auth_token[FLAT_TUNNEL_AUTH_TOKEN_MAX];
    size_t auth_token_length;
    uint64_t pending_ping_nonce;
    int ping_pending;
};

static void secure_zero(void *memory, size_t length) {
    volatile unsigned char *p = (volatile unsigned char *)memory;
    while (length--) *p++ = 0;
}

static void clear_token(FlatTunnelWsAdapter *adapter) {
    if (!adapter) return;
    secure_zero(adapter->auth_token, sizeof adapter->auth_token);
    adapter->auth_token_length = 0;
}

static void report_error(FlatTunnelWsAdapter *adapter, int code,
                         const char *message) {
    if (adapter && adapter->callbacks.on_error)
        adapter->callbacks.on_error(adapter->context, code, message);
}

static void fail_adapter(FlatTunnelWsAdapter *adapter, int code,
                         const char *message, int close_transport) {
    if (!adapter || adapter->state == FLAT_TUNNEL_WS_ADAPTER_CLOSED ||
        adapter->state == FLAT_TUNNEL_WS_ADAPTER_FAILED) return;
    adapter->state = FLAT_TUNNEL_WS_ADAPTER_FAILED;
    clear_token(adapter);
    adapter->ping_pending = 0;
    report_error(adapter, code, message);
    if (close_transport && adapter->callbacks.close_transport)
        adapter->callbacks.close_transport(adapter->context);
}

static int send_frame(FlatTunnelWsAdapter *adapter,
                      const FlatTunnelMessage *message) {
    unsigned char *wire;
    size_t wire_length = 0;
    int rc;
    if (!adapter || !message || !adapter->callbacks.send_binary)
        return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    wire = (unsigned char *)malloc(adapter->max_frame_bytes);
    if (!wire) return FLAT_TUNNEL_WS_ADAPTER_NO_MEMORY;
    rc = flat_tunnel_message_encode(message, wire, adapter->max_frame_bytes,
                                    &wire_length);
    if (rc != 0) {
        free(wire);
        return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    }
    rc = adapter->callbacks.send_binary(adapter->context, wire, wire_length);
    secure_zero(wire, wire_length);
    free(wire);
    if (rc != 0) {
        fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_TRANSPORT_ERROR,
                     "WebSocket binary send failed", 1);
        return FLAT_TUNNEL_WS_ADAPTER_TRANSPORT_ERROR;
    }
    return FLAT_TUNNEL_WS_ADAPTER_OK;
}

FlatTunnelWsAdapter *flat_tunnel_ws_adapter_create(
    const FlatTunnelWsAdapterCallbacks *callbacks, void *context,
    size_t max_frame_bytes) {
    FlatTunnelWsAdapter *adapter;
    if (!callbacks || !callbacks->send_binary ||
        max_frame_bytes < FLAT_TUNNEL_HEADER_SIZE + 4u ||
        max_frame_bytes > FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_MAX_PAYLOAD)
        return NULL;
    adapter = (FlatTunnelWsAdapter *)calloc(1, sizeof *adapter);
    if (!adapter) return NULL;
    adapter->callbacks = *callbacks;
    adapter->context = context;
    adapter->max_frame_bytes = max_frame_bytes;
    adapter->state = FLAT_TUNNEL_WS_ADAPTER_NEW;
    return adapter;
}

void flat_tunnel_ws_adapter_destroy(FlatTunnelWsAdapter *adapter) {
    if (!adapter) return;
    if (adapter->state != FLAT_TUNNEL_WS_ADAPTER_CLOSED &&
        adapter->state != FLAT_TUNNEL_WS_ADAPTER_FAILED)
        (void)flat_tunnel_ws_adapter_close(adapter);
    secure_zero(adapter, sizeof *adapter);
    free(adapter);
}

int flat_tunnel_ws_adapter_start(FlatTunnelWsAdapter *adapter,
                                 const unsigned char *token,
                                 size_t token_length) {
    FlatTunnelMessage message;
    int rc;
    if (!adapter || (!token && token_length) || token_length == 0 ||
        token_length > FLAT_TUNNEL_AUTH_TOKEN_MAX)
        return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    if (adapter->state != FLAT_TUNNEL_WS_ADAPTER_NEW)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    if (FLAT_TUNNEL_HEADER_SIZE + 2u + token_length > adapter->max_frame_bytes)
        return FLAT_TUNNEL_WS_ADAPTER_INVALID;

    memcpy(adapter->auth_token, token, token_length);
    adapter->auth_token_length = token_length;
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_HELLO;
    message.min_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    message.max_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    rc = send_frame(adapter, &message);
    if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) {
        clear_token(adapter);
        return rc;
    }
    adapter->state = FLAT_TUNNEL_WS_ADAPTER_HELLO_SENT;
    return FLAT_TUNNEL_WS_ADAPTER_OK;
}

static int decode_frame(const unsigned char *data, size_t length,
                        FlatTunnelFrame *frame, FlatTunnelMessage *message) {
    if (flat_tunnel_frame_decode(data, length, frame) != 0 ||
        flat_tunnel_message_decode(frame, message) != 0)
        return -1;
    return 0;
}

int flat_tunnel_ws_adapter_receive(FlatTunnelWsAdapter *adapter,
                                   int websocket_opcode,
                                   const unsigned char *data, size_t length) {
    FlatTunnelFrame frame;
    FlatTunnelMessage message;
    int rc;
    if (!adapter || (!data && length)) return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    if (adapter->state == FLAT_TUNNEL_WS_ADAPTER_CLOSED ||
        adapter->state == FLAT_TUNNEL_WS_ADAPTER_FAILED ||
        adapter->state == FLAT_TUNNEL_WS_ADAPTER_CLOSING)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    if (websocket_opcode != 2 || length < FLAT_TUNNEL_HEADER_SIZE ||
        length > adapter->max_frame_bytes || decode_frame(data, length,
                                                           &frame, &message) != 0) {
        fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                     "invalid or non-binary FLT1 WebSocket message", 1);
        return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
    }

    if (adapter->state == FLAT_TUNNEL_WS_ADAPTER_HELLO_SENT) {
        if (message.type == FLAT_TUNNEL_ERROR &&
            message.channel_id == FLAT_TUNNEL_CHANNEL_CONTROL) {
            char diagnostic[FLAT_TUNNEL_ERROR_MAX + 1u];
            size_t copy_length = message.error_length;
            if (copy_length > FLAT_TUNNEL_ERROR_MAX) copy_length = FLAT_TUNNEL_ERROR_MAX;
            if (copy_length) memcpy(diagnostic, message.error, copy_length);
            diagnostic[copy_length] = '\0';
            fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                         copy_length ? diagnostic : "remote rejected tunnel HELLO", 1);
            secure_zero(diagnostic, sizeof diagnostic);
            return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
        }
        if (message.type != FLAT_TUNNEL_HELLO_ACK ||
            message.channel_id != FLAT_TUNNEL_CHANNEL_CONTROL ||
            message.selected_version != FLAT_TUNNEL_PROTOCOL_VERSION) {
            fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                         "expected supported FLT1 HELLO_ACK", 1);
            return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
        }
        memset(&message, 0, sizeof message);
        message.type = FLAT_TUNNEL_AUTH;
        message.data = adapter->auth_token;
        message.data_length = (uint32_t)adapter->auth_token_length;
        rc = send_frame(adapter, &message);
        clear_token(adapter);
        if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) {
            fail_adapter(adapter, rc,
                         "unable to send AUTH after HELLO_ACK", 1);
            return rc;
        }
        adapter->state = FLAT_TUNNEL_WS_ADAPTER_AUTH_SENT;
        return FLAT_TUNNEL_WS_ADAPTER_OK;
    }
    if (adapter->state == FLAT_TUNNEL_WS_ADAPTER_AUTH_SENT) {
        if (message.type == FLAT_TUNNEL_AUTH_ERROR) {
            char diagnostic[FLAT_TUNNEL_ERROR_MAX + 1u];
            int error_status = message.status;
            size_t copy_length = message.error_length;
            if (copy_length > FLAT_TUNNEL_ERROR_MAX) copy_length = FLAT_TUNNEL_ERROR_MAX;
            if (copy_length) memcpy(diagnostic, message.error, copy_length);
            diagnostic[copy_length] = '\0';
            adapter->state = FLAT_TUNNEL_WS_ADAPTER_FAILED;
            clear_token(adapter);
            if (adapter->callbacks.on_error) {
                char combined[FLAT_TUNNEL_ERROR_MAX + 64u];
                snprintf(combined, sizeof combined, "authentication rejected (%d): %s",
                         error_status, copy_length ? diagnostic : "no diagnostic");
                adapter->callbacks.on_error(adapter->context,
                    FLAT_TUNNEL_WS_ADAPTER_AUTH_REJECTED, combined);
                secure_zero(combined, sizeof combined);
            }
            if (adapter->callbacks.close_transport)
                adapter->callbacks.close_transport(adapter->context);
            secure_zero(diagnostic, sizeof diagnostic);
            return FLAT_TUNNEL_WS_ADAPTER_AUTH_REJECTED;
        }
        if (message.type != FLAT_TUNNEL_AUTH_OK ||
            message.channel_id != FLAT_TUNNEL_CHANNEL_CONTROL ||
            message.data_length != 0) {
            fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                         "expected FLT1 AUTH_OK after AUTH", 1);
            return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
        }
        adapter->state = FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED;
        if (adapter->callbacks.on_ready)
            adapter->callbacks.on_ready(adapter->context);
        return FLAT_TUNNEL_WS_ADAPTER_OK;
    }
    if (adapter->state != FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED) {
        fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                     "unexpected FLT1 message before authentication", 1);
        return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
    }

    if (message.type == FLAT_TUNNEL_PING) {
        message.type = FLAT_TUNNEL_PONG;
        rc = send_frame(adapter, &message);
        return rc;
    }
    if (message.type == FLAT_TUNNEL_HELLO ||
        message.type == FLAT_TUNNEL_HELLO_ACK ||
        message.type == FLAT_TUNNEL_AUTH ||
        message.type == FLAT_TUNNEL_AUTH_OK ||
        message.type == FLAT_TUNNEL_AUTH_ERROR) {
        fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                     "unexpected handshake message after authentication", 1);
        return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
    }
    if (message.type == FLAT_TUNNEL_PONG) {
        if (!adapter->ping_pending || message.nonce != adapter->pending_ping_nonce) {
            fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR,
                         "unexpected or mismatched tunnel PONG nonce", 1);
            return FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR;
        }
        adapter->ping_pending = 0;
        adapter->pending_ping_nonce = 0;
        if (adapter->callbacks.on_pong)
            adapter->callbacks.on_pong(adapter->context, message.nonce);
        return FLAT_TUNNEL_WS_ADAPTER_OK;
    }
    if (adapter->callbacks.on_message)
        adapter->callbacks.on_message(adapter->context, &message);
    return FLAT_TUNNEL_WS_ADAPTER_OK;
}

int flat_tunnel_ws_adapter_send(FlatTunnelWsAdapter *adapter,
                                const FlatTunnelMessage *message) {
    if (!adapter || !message) return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    if (adapter->state != FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    if (message->type == FLAT_TUNNEL_HELLO ||
        message->type == FLAT_TUNNEL_AUTH ||
        message->type == FLAT_TUNNEL_AUTH_OK ||
        message->type == FLAT_TUNNEL_AUTH_ERROR ||
        message->type == FLAT_TUNNEL_PING ||
        message->type == FLAT_TUNNEL_PONG)
        return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    return send_frame(adapter, message);
}

int flat_tunnel_ws_adapter_ping(FlatTunnelWsAdapter *adapter, uint64_t nonce) {
    FlatTunnelMessage message;
    if (!adapter) return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    if (adapter->state != FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED ||
        adapter->ping_pending)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_PING;
    message.nonce = nonce;
    {
        int rc = send_frame(adapter, &message);
        if (rc == FLAT_TUNNEL_WS_ADAPTER_OK) {
            adapter->pending_ping_nonce = nonce;
            adapter->ping_pending = 1;
        }
        return rc;
    }
}

void flat_tunnel_ws_adapter_transport_error(FlatTunnelWsAdapter *adapter,
                                            const char *message) {
    if (!adapter) return;
    fail_adapter(adapter, FLAT_TUNNEL_WS_ADAPTER_TRANSPORT_ERROR,
                 message ? message : "WebSocket transport error", 0);
}

void flat_tunnel_ws_adapter_transport_closed(FlatTunnelWsAdapter *adapter) {
    if (!adapter || adapter->terminal_notified) return;
    adapter->terminal_notified = 1;
    clear_token(adapter);
    adapter->ping_pending = 0;
    adapter->state = FLAT_TUNNEL_WS_ADAPTER_CLOSED;
    if (adapter->callbacks.on_closed)
        adapter->callbacks.on_closed(adapter->context);
}

int flat_tunnel_ws_adapter_close(FlatTunnelWsAdapter *adapter) {
    if (!adapter) return FLAT_TUNNEL_WS_ADAPTER_INVALID;
    if (adapter->state == FLAT_TUNNEL_WS_ADAPTER_CLOSED ||
        adapter->state == FLAT_TUNNEL_WS_ADAPTER_FAILED)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    if (adapter->state == FLAT_TUNNEL_WS_ADAPTER_CLOSING)
        return FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR;
    adapter->state = FLAT_TUNNEL_WS_ADAPTER_CLOSING;
    clear_token(adapter);
    adapter->ping_pending = 0;
    if (adapter->callbacks.close_transport)
        adapter->callbacks.close_transport(adapter->context);
    return FLAT_TUNNEL_WS_ADAPTER_OK;
}

FlatTunnelWsAdapterState flat_tunnel_ws_adapter_state(
    const FlatTunnelWsAdapter *adapter) {
    return adapter ? adapter->state : FLAT_TUNNEL_WS_ADAPTER_CLOSED;
}
