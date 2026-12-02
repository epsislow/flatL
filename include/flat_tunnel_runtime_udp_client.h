#ifndef FLAT_TUNNEL_RUNTIME_UDP_CLIENT_H
#define FLAT_TUNNEL_RUNTIME_UDP_CLIENT_H

#include "flat_runtime_virtual_udp.h"
#include "flat_tunnel_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelRuntimeUdpClient FlatTunnelRuntimeUdpClient;
typedef int (*FlatTunnelRuntimeUdpSendMessage)(void *context,
        const FlatTunnelMessage *message);
typedef int (*FlatTunnelRuntimeUdpRoute)(void *context, const char *host,
        uint16_t port);

typedef struct FlatTunnelRuntimeUdpClientConfig {
    size_t max_channels;
    size_t max_pending_datagrams;
    size_t max_pending_bytes;
} FlatTunnelRuntimeUdpClientConfig;
typedef struct FlatTunnelRuntimeUdpClientCallbacks {
    FlatTunnelRuntimeUdpSendMessage send_message;
    FlatTunnelRuntimeUdpRoute route;
} FlatTunnelRuntimeUdpClientCallbacks;

FlatTunnelRuntimeUdpClient *flat_tunnel_runtime_udp_client_create(
        FlatRuntimeVirtualUdp *udp, const FlatTunnelRuntimeUdpClientConfig *config,
        const FlatTunnelRuntimeUdpClientCallbacks *callbacks, void *context);
void flat_tunnel_runtime_udp_client_destroy(FlatTunnelRuntimeUdpClient *client);
const FlatRuntimeVirtualUdpRemoteOps *flat_tunnel_runtime_udp_client_ops(void);
int flat_tunnel_runtime_udp_client_message(FlatTunnelRuntimeUdpClient *client,
        const FlatTunnelMessage *message);
size_t flat_tunnel_runtime_udp_client_poll(FlatTunnelRuntimeUdpClient *client,
        size_t max_datagrams);
void flat_tunnel_runtime_udp_client_transport_failed(FlatTunnelRuntimeUdpClient *client);
/* Re-enable an empty client after a new authenticated FLT1 transport is ready. */
int flat_tunnel_runtime_udp_client_restart(FlatTunnelRuntimeUdpClient *client);
size_t flat_tunnel_runtime_udp_client_channels(const FlatTunnelRuntimeUdpClient *client);
size_t flat_tunnel_runtime_udp_client_pending_bytes(const FlatTunnelRuntimeUdpClient *client);

#ifdef __cplusplus
}
#endif
#endif
