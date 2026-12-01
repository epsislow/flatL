#ifndef FLAT_TUNNEL_TCP_FORWARD_H
#define FLAT_TUNNEL_TCP_FORWARD_H

#include "flat_tcp_transport.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelTcpForwarder FlatTunnelTcpForwarder;

typedef enum FlatTunnelTcpForwardEvent {
    FLAT_TUNNEL_TCP_FORWARD_REMOTE_EOF = 1,
    FLAT_TUNNEL_TCP_FORWARD_CLOSED = 2,
    FLAT_TUNNEL_TCP_FORWARD_ERROR = 3
} FlatTunnelTcpForwardEvent;

typedef struct FlatTunnelTcpForwardConfig {
    size_t max_channels;             /* 1..4096 */
    size_t per_channel_buffer_bytes; /* each direction, 1..16 MiB */
    size_t total_buffer_bytes;       /* aggregate queued bytes, 1..256 MiB */
    size_t io_budget_bytes;          /* per channel per poll, 1..1 MiB */
    size_t window_bytes;             /* 0=legacy unlimited; otherwise 1..16 MiB per channel */
    size_t session_window_bytes;    /* 0=disabled; otherwise 1..256 MiB aggregate per peer */
} FlatTunnelTcpForwardConfig;

typedef struct FlatTunnelTcpForwardCallbacks {
    /* Synchronously copies/queues bytes to the peer. 0=accepted, 1=backpressure,
     * -1=fatal. On backpressure the forwarder retains the bytes. */
    int (*send_data)(void *context, uint64_t peer_id, uint32_t channel_id,
                     const unsigned char *data, size_t length);
    /* Notify peer that destination has closed its write direction. */
    int (*send_shutdown_write)(void *context, uint64_t peer_id, uint32_t channel_id);
    /* Grant more peer->destination receive credit after queued bytes are
     * written to the destination. Control messages must be accepted. */
    int (*send_window_update)(void *context, uint64_t peer_id, uint32_t channel_id,
                              uint32_t credit);
    /* Called once after both directions are half-closed and buffers drained,
     * or with ERROR/CLOSED when the channel must be torn down. */
    void (*on_event)(void *context, uint64_t peer_id, uint32_t channel_id,
                     FlatTunnelTcpForwardEvent event, const char *error);
} FlatTunnelTcpForwardCallbacks;

FlatTunnelTcpForwarder *flat_tunnel_tcp_forward_create(
    const FlatTunnelTcpForwardConfig *config,
    const FlatTunnelTcpForwardCallbacks *callbacks, void *callback_context);
/* Takes ownership of socket on success. Duplicate peer/channel is rejected. */
int flat_tunnel_tcp_forward_attach(FlatTunnelTcpForwarder *forwarder,
                                   uint64_t peer_id, uint32_t channel_id,
                                   FlatTcpDescriptor socket);
/* Queue TCP_DATA received from peer. 0=queued, 1=bounded backpressure, -1=invalid. */
int flat_tunnel_tcp_forward_peer_data(FlatTunnelTcpForwarder *forwarder,
                                      uint64_t peer_id, uint32_t channel_id,
                                      const unsigned char *data, size_t length);
/* Advertise the session receive window once per peer (WINDOW_UPDATE channel 0). */
int flat_tunnel_tcp_forward_advertise_session_window(FlatTunnelTcpForwarder *forwarder,
                                                       uint64_t peer_id);
/* Add channel credit (nonzero channel) or session credit (channel 0) granted
 * by the peer for destination->peer TCP_DATA. Rejects zero/overflow. */
int flat_tunnel_tcp_forward_add_peer_credit(FlatTunnelTcpForwarder *forwarder,
                                             uint64_t peer_id, uint32_t channel_id,
                                             uint32_t credit);
/* Peer sent TCP_SHUTDOWN_WRITE; destination write is shut down after queued data. */
int flat_tunnel_tcp_forward_peer_shutdown_write(FlatTunnelTcpForwarder *forwarder,
                                                uint64_t peer_id, uint32_t channel_id);
/* Nonblocking read/write and peer queue flush. Call regularly from relay loop. */
size_t flat_tunnel_tcp_forward_poll(FlatTunnelTcpForwarder *forwarder);
/* Explicit TCP_CLOSE or peer disconnect. */
void flat_tunnel_tcp_forward_close(FlatTunnelTcpForwarder *forwarder,
                                   uint64_t peer_id, uint32_t channel_id);
void flat_tunnel_tcp_forward_peer_closed(FlatTunnelTcpForwarder *forwarder,
                                         uint64_t peer_id);
size_t flat_tunnel_tcp_forward_channels(const FlatTunnelTcpForwarder *forwarder);
size_t flat_tunnel_tcp_forward_buffered(const FlatTunnelTcpForwarder *forwarder);
void flat_tunnel_tcp_forward_destroy(FlatTunnelTcpForwarder *forwarder);

#ifdef __cplusplus
}
#endif
#endif
