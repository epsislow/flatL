#ifndef FLAT_TUNNEL_WS_GATEWAY_H
#define FLAT_TUNNEL_WS_GATEWAY_H

#include "flat_tunnel_messages.h"
#include "flat_tunnel_session.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsGateway FlatTunnelWsGateway;

/* send_binary callback may return this value when its bounded output queue is
 * full. The gateway preserves its authenticated state so the host can retry. */
#define FLAT_TUNNEL_WS_SEND_BACKPRESSURE (-2)
/* receive() returns this without failing the authenticated session when the
 * application callback cannot accept the complete message yet. The caller
 * must retain the WebSocket message and retry it after downstream capacity frees. */
#define FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE (-2)

typedef enum FlatTunnelWsGatewayState {
    FLAT_TUNNEL_WS_GATEWAY_NEW = 0,
    FLAT_TUNNEL_WS_GATEWAY_VERSION_NEGOTIATED = 1,
    FLAT_TUNNEL_WS_GATEWAY_AUTHENTICATED = 2,
    FLAT_TUNNEL_WS_GATEWAY_CLOSED = 3,
    FLAT_TUNNEL_WS_GATEWAY_FAILED = 4
} FlatTunnelWsGatewayState;

typedef int (*FlatTunnelGatewaySendBinary)(void *context,
                                           const unsigned char *data,
                                           size_t length);
typedef void (*FlatTunnelGatewayCloseTransport)(void *context);
typedef void (*FlatTunnelGatewayOnMessage)(void *context,
                                           const FlatTunnelMessage *message);
typedef int (*FlatTunnelGatewayOnMessageResult)(void *context,
                                                const FlatTunnelMessage *message);
typedef void (*FlatTunnelGatewayOnError)(void *context, int code,
                                         const char *message);

typedef struct FlatTunnelWsGatewayCallbacks {
    FlatTunnelGatewaySendBinary send_binary;
    FlatTunnelGatewayCloseTransport close_transport;
    FlatTunnelAuthVerify verify_auth;
    FlatTunnelGatewayOnMessage on_message;
    /* Optional result-bearing variant. When set it takes precedence over
     * on_message; return RECEIVE_BACKPRESSURE to request an exact retry. */
    FlatTunnelGatewayOnMessageResult on_message_result;
    FlatTunnelGatewayOnError on_error;
} FlatTunnelWsGatewayCallbacks;

/* Server-side FLT1 handshake/session adapter. The WebSocket host supplies one
 * complete message per receive call and sends complete binary messages through
 * send_binary. All calls belong to one serialized connection event loop.
 * Callbacks must not re-enter this object or destroy it; defer such work. */
FlatTunnelWsGateway *flat_tunnel_ws_gateway_create(
    const FlatTunnelWsGatewayCallbacks *callbacks, void *context,
    size_t max_frame_bytes);
void flat_tunnel_ws_gateway_destroy(FlatTunnelWsGateway *gateway);
int flat_tunnel_ws_gateway_receive(FlatTunnelWsGateway *gateway,
                                   int websocket_opcode,
                                   const unsigned char *data, size_t length);
int flat_tunnel_ws_gateway_send(FlatTunnelWsGateway *gateway,
                                const FlatTunnelMessage *message);
void flat_tunnel_ws_gateway_transport_closed(FlatTunnelWsGateway *gateway);
FlatTunnelWsGatewayState flat_tunnel_ws_gateway_state(
    const FlatTunnelWsGateway *gateway);

#ifdef __cplusplus
}
#endif
#endif
