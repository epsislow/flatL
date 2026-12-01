#ifndef FLAT_TUNNEL_TCP_BRIDGE_H
#define FLAT_TUNNEL_TCP_BRIDGE_H

#include "flat_tunnel_tcp_open.h"
#include "flat_tunnel_tcp_forward.h"
#include "flat_tunnel_tcp_listener.h"
#include "flat_tunnel_udp_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelTcpBridge FlatTunnelTcpBridge;

typedef struct FlatTunnelTcpBridgeConfig {
    FlatTunnelTcpOpenConfig open;
    FlatTunnelTcpForwardConfig forward;
    /* Zero max_listeners disables remote TCP_LISTEN support. */
    FlatTunnelTcpListenerConfig listener;
    /* Zero max_sockets disables remote UDP_BIND/UDP_DATAGRAM support. */
    FlatTunnelUdpBridgeConfig udp;
} FlatTunnelTcpBridgeConfig;

typedef struct FlatTunnelTcpBridgeCallbacks {
    /* Must synchronously copy/queue the message. 0=queued, 1 or -2=retryable
     * backpressure, -1=fatal. Control messages (TCP_OPENED/TCP_CLOSE/
     * TCP_LISTENED/UDP_BOUND) must return 0. */
    int (*send_message)(void *context, uint64_t peer_id,
                        const FlatTunnelMessage *message);
    void (*on_channel_event)(void *context, uint64_t peer_id,
                            uint32_t channel_id, const char *event,
                            const char *error);
} FlatTunnelTcpBridgeCallbacks;

FlatTunnelTcpBridge *flat_tunnel_tcp_bridge_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelTcpBridgeConfig *config,
    const FlatTunnelTcpBridgeCallbacks *callbacks, void *callback_context);
/* Feed authenticated messages delivered by the relay. 0=handled, 1=ignored,
 * -2=bounded backpressure, -1=protocol/state error. */
int flat_tunnel_tcp_bridge_message(FlatTunnelTcpBridge *bridge,
                                   uint64_t peer_id,
                                   const FlatTunnelMessage *message);
/* Drive DNS/connect completion and TCP stream forwarding from relay loop. */
size_t flat_tunnel_tcp_bridge_poll(FlatTunnelTcpBridge *bridge);
void flat_tunnel_tcp_bridge_peer_closed(FlatTunnelTcpBridge *bridge,
                                        uint64_t peer_id);
size_t flat_tunnel_tcp_bridge_channels(const FlatTunnelTcpBridge *bridge);
size_t flat_tunnel_tcp_bridge_buffered(const FlatTunnelTcpBridge *bridge);
size_t flat_tunnel_tcp_bridge_udp_sockets(const FlatTunnelTcpBridge *bridge);
size_t flat_tunnel_tcp_bridge_udp_pending_bytes(const FlatTunnelTcpBridge *bridge);
void flat_tunnel_tcp_bridge_destroy(FlatTunnelTcpBridge *bridge);

#ifdef __cplusplus
}
#endif
#endif
