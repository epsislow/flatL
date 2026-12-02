#ifndef FLAT_TUNNEL_RUNTIME_TCP_CLIENT_H
#define FLAT_TUNNEL_RUNTIME_TCP_CLIENT_H

#include "flat_runtime_virtual_tcp.h"
#include "flat_tunnel_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelRuntimeTcpClient FlatTunnelRuntimeTcpClient;
typedef int (*FlatTunnelRuntimeTcpSendMessage)(void *context,
                                               const FlatTunnelMessage *message);
typedef int (*FlatTunnelRuntimeTcpRoute)(void *context, const char *host,
                                         uint16_t port);

typedef struct FlatTunnelRuntimeTcpClientConfig {
    size_t initial_receive_window_bytes;
    size_t max_pending_receive_bytes;
    size_t max_pending_receive_frames;
    size_t max_channels;
    uint32_t initial_session_window_bytes;
} FlatTunnelRuntimeTcpClientConfig;

typedef struct FlatTunnelRuntimeTcpClientCallbacks {
    FlatTunnelRuntimeTcpSendMessage send_message;
    FlatTunnelRuntimeTcpRoute route;
} FlatTunnelRuntimeTcpClientCallbacks;

/* Binds the runtime's external TCP peer contract to authenticated FLT1
 * messages. All calls are serialized on the browser/event-loop thread.
 * send_message returns 0=queued, -2=bounded transport backpressure, -1=fatal. */
FlatTunnelRuntimeTcpClient *flat_tunnel_runtime_tcp_client_create(
    FlatRuntimeVirtualTcp *runtime_tcp,
    const FlatTunnelRuntimeTcpClientConfig *config,
    const FlatTunnelRuntimeTcpClientCallbacks *callbacks, void *context);
void flat_tunnel_runtime_tcp_client_destroy(FlatTunnelRuntimeTcpClient *client);
const FlatRuntimeVirtualTcpRemoteOps *flat_tunnel_runtime_tcp_client_ops(void);
/* Feed one authenticated message. DATA is copied into a bounded FIFO before
 * returning; when runtime event delivery is backpressured it is retained and
 * retried after the corresponding FlatL event is consumed. */
int flat_tunnel_runtime_tcp_client_message(FlatTunnelRuntimeTcpClient *client,
                                            const FlatTunnelMessage *message);
/* Call after AUTH_OK. Advertises the aggregate receive window once per FLT1
 * session. */
int flat_tunnel_runtime_tcp_client_start(FlatTunnelRuntimeTcpClient *client);
/* Reset an idle bridge for a newly authenticated WebSocket session. Fails if
 * any old channel remains, so channel state can never cross sessions. */
int flat_tunnel_runtime_tcp_client_restart(FlatTunnelRuntimeTcpClient *client);
size_t flat_tunnel_runtime_tcp_client_channels(const FlatTunnelRuntimeTcpClient *client);
size_t flat_tunnel_runtime_tcp_client_pending_bytes(const FlatTunnelRuntimeTcpClient *client);
/* Last outbound send diagnostic, intended for FLEditor support/status UI. */
const char *flat_tunnel_runtime_tcp_client_send_debug(const FlatTunnelRuntimeTcpClient *client);
/* Fail every active remote peer after its persistent WebSocket session is lost. */
void flat_tunnel_runtime_tcp_client_transport_failed(FlatTunnelRuntimeTcpClient *client,
                                                       const char *message);

#ifdef __cplusplus
}
#endif
#endif
