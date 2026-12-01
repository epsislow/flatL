#ifndef FLAT_TUNNEL_TCP_LISTENER_H
#define FLAT_TUNNEL_TCP_LISTENER_H

#include "flat_tcp_transport.h"
#include "flat_tunnel_messages.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelTcpListenerManager FlatTunnelTcpListenerManager;

typedef struct FlatTunnelTcpListenerConfig {
    size_t max_listeners;          /* 1..1024 */
    size_t max_peers;              /* 1..4096; preserves per-peer channel ID sequence */
    size_t max_accepted_sockets;   /* 1..4096, aggregate */
    size_t max_accepts_per_poll;  /* 1..64 per listener */
    int default_backlog;           /* 1..1024 */
} FlatTunnelTcpListenerConfig;

typedef struct FlatTunnelTcpListenerCallbacks {
    /* On accepted, socket ownership transfers to callback only on return 0. */
    int (*on_accepted)(void *context, uint64_t peer_id,
                       uint32_t listener_channel_id, uint32_t peer_channel_id,
                       FlatTcpDescriptor socket, const FlatTcpAddress *remote);
    void (*on_listen_result)(void *context, uint64_t peer_id,
                             uint32_t channel_id, int status,
                             uint16_t bound_port, const char *error);
    void (*on_listener_stopped)(void *context, uint64_t peer_id,
                                uint32_t channel_id);
} FlatTunnelTcpListenerCallbacks;

FlatTunnelTcpListenerManager *flat_tunnel_tcp_listener_create(
    const FlatTunnelTcpListenerConfig *config,
    const FlatTunnelTcpListenerCallbacks *callbacks, void *callback_context);
/* Authenticated TCP_LISTEN/TCP_STOP_LISTENER operations only. */
int flat_tunnel_tcp_listener_message(FlatTunnelTcpListenerManager *manager,
                                     uint64_t peer_id,
                                     const FlatTunnelMessage *message);
/* Nonblocking accept pump. */
size_t flat_tunnel_tcp_listener_poll(FlatTunnelTcpListenerManager *manager);
void flat_tunnel_tcp_listener_peer_closed(FlatTunnelTcpListenerManager *manager,
                                          uint64_t peer_id);
size_t flat_tunnel_tcp_listener_count(const FlatTunnelTcpListenerManager *manager);
size_t flat_tunnel_tcp_listener_accepted_count(const FlatTunnelTcpListenerManager *manager);
/* Release one accepted-socket quota after its forwarded TCP channel closes. */
void flat_tunnel_tcp_listener_accepted_closed(FlatTunnelTcpListenerManager *manager,
                                               uint64_t peer_id, uint32_t channel_id);
void flat_tunnel_tcp_listener_destroy(FlatTunnelTcpListenerManager *manager);

#ifdef __cplusplus
}
#endif
#endif
