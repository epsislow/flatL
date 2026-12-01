#ifndef FLAT_TUNNEL_UDP_BRIDGE_H
#define FLAT_TUNNEL_UDP_BRIDGE_H

#include "flat_tunnel_destination_policy.h"
#include "flat_tunnel_messages.h"
#include "flat_udp_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelUdpBridge FlatTunnelUdpBridge;

typedef struct FlatTunnelUdpBridgeConfig {
    size_t max_sockets;              /* 1..4096 aggregate */
    size_t max_sockets_per_peer;     /* 1..256 */
    size_t max_datagrams_per_poll;   /* 1..256 per socket */
    size_t max_datagram_bytes;       /* 1..65507 */
    unsigned dns_workers;            /* 0 disables DNS; otherwise 1..4 */
    size_t dns_max_pending;          /* required when DNS enabled; 1..1024 */
    uint32_t dns_timeout_ms;         /* 1..300000; default 5000 when DNS enabled */
} FlatTunnelUdpBridgeConfig;

typedef struct FlatTunnelUdpBridgeCallbacks {
    /* Must synchronously copy/queue the datagram. 0=queued, -2=retryable
     * relay backpressure, -1=fatal. */
    int (*send_message)(void *context, uint64_t peer_id,
                        const FlatTunnelMessage *message);
    void (*on_channel_event)(void *context, uint64_t peer_id,
                             uint32_t channel_id, const char *event,
                             const char *error);
} FlatTunnelUdpBridgeCallbacks;

FlatTunnelUdpBridge *flat_tunnel_udp_bridge_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelUdpBridgeConfig *config,
    const FlatTunnelUdpBridgeCallbacks *callbacks, void *callback_context);
/* Authenticated UDP_BIND / UDP_DATAGRAM / UDP_CLOSE. Hostnames on UDP_DATAGRAM
 * are resolved asynchronously when DNS is enabled; the resolved address is
 * pinned for subsequent datagrams to the same host/port on that channel. 0=handled,
 * -2=retry same message after WOULD_BLOCK, -1=invalid or denied. */
int flat_tunnel_udp_bridge_message(FlatTunnelUdpBridge *bridge,
                                   uint64_t peer_id,
                                   const FlatTunnelMessage *message);
/* Nonblocking receive pump; one pending datagram per socket is retained when
 * the relay outbound queue is full. */
size_t flat_tunnel_udp_bridge_poll(FlatTunnelUdpBridge *bridge);
void flat_tunnel_udp_bridge_peer_closed(FlatTunnelUdpBridge *bridge,
                                        uint64_t peer_id);
size_t flat_tunnel_udp_bridge_sockets(const FlatTunnelUdpBridge *bridge);
size_t flat_tunnel_udp_bridge_pending_bytes(const FlatTunnelUdpBridge *bridge);
/* Cumulative asynchronous hostname lookups successfully admitted. */
size_t flat_tunnel_udp_bridge_dns_lookups(const FlatTunnelUdpBridge *bridge);
void flat_tunnel_udp_bridge_destroy(FlatTunnelUdpBridge *bridge);

#ifdef __cplusplus
}
#endif
#endif
