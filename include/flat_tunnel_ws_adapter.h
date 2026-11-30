#ifndef FLAT_TUNNEL_WS_ADAPTER_H
#define FLAT_TUNNEL_WS_ADAPTER_H

#include "flat_tunnel_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsAdapter FlatTunnelWsAdapter;

typedef enum FlatTunnelWsAdapterState {
    FLAT_TUNNEL_WS_ADAPTER_NEW = 0,
    FLAT_TUNNEL_WS_ADAPTER_HELLO_SENT = 1,
    FLAT_TUNNEL_WS_ADAPTER_AUTH_SENT = 2,
    FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED = 3,
    FLAT_TUNNEL_WS_ADAPTER_CLOSING = 4,
    FLAT_TUNNEL_WS_ADAPTER_CLOSED = 5,
    FLAT_TUNNEL_WS_ADAPTER_FAILED = 6
} FlatTunnelWsAdapterState;

typedef enum FlatTunnelWsAdapterResult {
    FLAT_TUNNEL_WS_ADAPTER_OK = 0,
    FLAT_TUNNEL_WS_ADAPTER_INVALID = -1,
    FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR = -2,
    FLAT_TUNNEL_WS_ADAPTER_TRANSPORT_ERROR = -3,
    FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR = -4,
    FLAT_TUNNEL_WS_ADAPTER_AUTH_REJECTED = -5,
    FLAT_TUNNEL_WS_ADAPTER_NO_MEMORY = -6
} FlatTunnelWsAdapterResult;

/* The transport owns WebSocket framing. send_binary must send exactly one
 * complete binary WebSocket message; it must not retain the supplied bytes.
 * close_transport is optional and must be safe to call once. */
typedef int (*FlatTunnelWsSendBinary)(void *context,
                                      const unsigned char *data, size_t length);
typedef void (*FlatTunnelWsCloseTransport)(void *context);
typedef void (*FlatTunnelWsOnReady)(void *context);
typedef void (*FlatTunnelWsOnMessage)(void *context,
                                      const FlatTunnelMessage *message);
typedef void (*FlatTunnelWsOnError)(void *context, int code,
                                    const char *message);
typedef void (*FlatTunnelWsOnClosed)(void *context);
typedef void (*FlatTunnelWsOnPong)(void *context, uint64_t nonce);

typedef struct FlatTunnelWsAdapterCallbacks {
    FlatTunnelWsSendBinary send_binary;
    FlatTunnelWsCloseTransport close_transport;
    FlatTunnelWsOnReady on_ready;
    FlatTunnelWsOnMessage on_message;
    FlatTunnelWsOnError on_error;
    FlatTunnelWsOnClosed on_closed;
    FlatTunnelWsOnPong on_pong;
} FlatTunnelWsAdapterCallbacks;

/* A serialized-event-loop adapter between complete WebSocket binary messages
 * and FLT1 tunnel frames. It is not internally synchronized. Callback payload
 * pointers are borrowed and valid only for the duration of the callback.
 * Callbacks must not re-enter adapter methods or destroy the adapter; defer
 * such work until the callback returns. */
FlatTunnelWsAdapter *flat_tunnel_ws_adapter_create(
    const FlatTunnelWsAdapterCallbacks *callbacks, void *context,
    size_t max_frame_bytes);
void flat_tunnel_ws_adapter_destroy(FlatTunnelWsAdapter *adapter);

/* Sends HELLO first. The credential is held in a bounded adapter buffer only
 * until a valid HELLO_ACK arrives, then copied into the AUTH frame and erased.
 * It is also erased on failure, close or destruction. */
int flat_tunnel_ws_adapter_start(FlatTunnelWsAdapter *adapter,
                                 const unsigned char *token,
                                 size_t token_length);

/* Feed one complete WebSocket message. Tunnel frames must use binary opcode;
 * text, continuation and WebSocket control opcodes are rejected here because
 * ping/pong/close control frames belong to the WebSocket transport itself. */
int flat_tunnel_ws_adapter_receive(FlatTunnelWsAdapter *adapter,
                                   int websocket_opcode,
                                   const unsigned char *data, size_t length);

/* Send one operation message after AUTH_OK. PING is exposed separately so its
 * nonce can be matched against the PONG callback. */
int flat_tunnel_ws_adapter_send(FlatTunnelWsAdapter *adapter,
                                const FlatTunnelMessage *message);
int flat_tunnel_ws_adapter_ping(FlatTunnelWsAdapter *adapter, uint64_t nonce);

/* Notify the adapter that the underlying WebSocket failed or closed. */
void flat_tunnel_ws_adapter_transport_error(FlatTunnelWsAdapter *adapter,
                                            const char *message);
void flat_tunnel_ws_adapter_transport_closed(FlatTunnelWsAdapter *adapter);

/* Begin local close. This does not invent an FLT1 close frame: it asks the
 * WebSocket transport to close and waits for its terminal callback. */
int flat_tunnel_ws_adapter_close(FlatTunnelWsAdapter *adapter);
FlatTunnelWsAdapterState flat_tunnel_ws_adapter_state(
    const FlatTunnelWsAdapter *adapter);

#ifdef __cplusplus
}
#endif
#endif
