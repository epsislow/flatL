#ifndef FLAT_TUNNEL_TCP_OPEN_H
#define FLAT_TUNNEL_TCP_OPEN_H

#include "flat_tunnel_connector.h"
#include "flat_tunnel_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelTcpOpenManager FlatTunnelTcpOpenManager;

typedef enum FlatTunnelTcpOpenStatus {
    FLAT_TUNNEL_TCP_OPEN_OK = 0,
    FLAT_TUNNEL_TCP_OPEN_FAILED = 1,
    FLAT_TUNNEL_TCP_OPEN_TIMEOUT = 2,
    FLAT_TUNNEL_TCP_OPEN_CANCELLED = 3,
    FLAT_TUNNEL_TCP_OPEN_CAPACITY = 4
} FlatTunnelTcpOpenStatus;

typedef struct FlatTunnelTcpOpenConfig {
    unsigned resolver_workers;       /* 1..4 */
    size_t max_pending;              /* 1..1024; DNS + connecting + completion */
    size_t max_channels;             /* 1..4096 */
    uint32_t timeout_ms;             /* total DNS + connect deadline, 1..300000 */
} FlatTunnelTcpOpenConfig;

typedef struct FlatTunnelTcpOpenCallbacks {
    /* Called on the thread driving manager_poll(). On success, socket ownership
     * transfers to the callback. On failure socket is INVALID. The callback
     * should queue TCP_OPENED through the relay; do not block or re-enter. */
    void (*on_result)(void *context, uint64_t peer_id, uint32_t channel_id,
                      FlatTunnelTcpOpenStatus status, const char *error,
                      FlatTcpDescriptor socket, const FlatTcpAddress *remote);
    /* Called when an established channel is closed or its peer disconnects.
     * The host owns the transferred socket and must close/release it here. */
    void (*on_channel_close)(void *context, uint64_t peer_id, uint32_t channel_id);
} FlatTunnelTcpOpenCallbacks;

FlatTunnelTcpOpenManager *flat_tunnel_tcp_open_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelTcpOpenConfig *config,
    const FlatTunnelTcpOpenCallbacks *callbacks, void *callback_context);
/* Submit an authenticated TCP_OPEN. 0=accepted asynchronously, 1=duplicate,
 * 2=capacity exhausted, -1=invalid or policy denied. */
int flat_tunnel_tcp_open_submit(FlatTunnelTcpOpenManager *manager,
                                uint64_t peer_id,
                                const FlatTunnelMessage *message);
/* Drive resolver completions and nonblocking connect progress. wait_ms bounds
 * connector readiness waits; use 0 when integrated into an existing relay loop. */
size_t flat_tunnel_tcp_open_poll(FlatTunnelTcpOpenManager *manager,
                                 uint32_t wait_ms);
/* Cancel one channel or every channel belonging to a disconnected peer. */
void flat_tunnel_tcp_open_close_channel(FlatTunnelTcpOpenManager *manager,
                                        uint64_t peer_id, uint32_t channel_id);
void flat_tunnel_tcp_open_peer_closed(FlatTunnelTcpOpenManager *manager,
                                      uint64_t peer_id);
size_t flat_tunnel_tcp_open_pending(const FlatTunnelTcpOpenManager *manager);
size_t flat_tunnel_tcp_open_channels(const FlatTunnelTcpOpenManager *manager);
void flat_tunnel_tcp_open_destroy(FlatTunnelTcpOpenManager *manager);

#ifdef __cplusplus
}
#endif
#endif
