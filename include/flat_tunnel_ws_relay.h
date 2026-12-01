#ifndef FLAT_TUNNEL_WS_RELAY_H
#define FLAT_TUNNEL_WS_RELAY_H

#include "flat_tunnel_ws_native.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsRelay FlatTunnelWsRelay;
typedef struct FlatTunnelTcpBridge FlatTunnelTcpBridge;

typedef struct FlatTunnelWsRelayCallbacks {
    FlatTunnelAuthVerify verify_auth;
    /* Optional identity-aware verifier. It supersedes verify_auth when set and
     * receives the stable peer id so hosts can bind an authenticated tenant
     * identity to that peer before authorization callbacks run. */
    int (*verify_auth_peer)(void *context, uint64_t peer_id,
                            const unsigned char *token, size_t token_length);
    void (*on_peer_open)(void *context, uint64_t peer_id);
    void (*on_peer_message)(void *context, uint64_t peer_id,
                            const FlatTunnelMessage *message);
    /* Optional destination gate for TCP_OPEN. Return 0 to allow; nonzero
     * rejects the request with TCP_OPENED status=1. This runs after FLT1 AUTH
     * and before on_peer_message. DNS-resolved IPs must be checked separately
     * by the host before opening the numeric address. */
    int (*authorize_tcp_open)(void *context, uint64_t peer_id,
                              const unsigned char *host, uint16_t host_length,
                              uint16_t port);
    /* TCP_LISTEN is deny-by-default; explicitly authorize the requested bind
     * address/port before a native listener can be created. */
    int (*authorize_tcp_listen)(void *context, uint64_t peer_id,
                                const unsigned char *host, uint16_t host_length,
                                uint16_t port);
    /* UDP_BIND is deny-by-default; authorize the local bind address/port. */
    int (*authorize_udp_bind)(void *context, uint64_t peer_id,
                              const unsigned char *host, uint16_t host_length,
                              uint16_t port);
    void (*on_peer_close)(void *context, uint64_t peer_id);
    void (*on_peer_error)(void *context, uint64_t peer_id, int code,
                          const char *message);
} FlatTunnelWsRelayCallbacks;

typedef struct FlatTunnelWsRelayConfig {
    int backlog;
    size_t max_peers;
    size_t max_pending_upgrades;
    size_t max_frame_bytes;
    size_t max_peer_queue_bytes;
    size_t max_peer_queue_frames;
    size_t max_total_queue_bytes;
    /* Capacity reserved for FLT1 control frames so bulk TCP_DATA cannot
     * starve OPENED/CLOSE/SHUTDOWN/ERROR delivery. Zero selects defaults. */
    size_t control_reserve_bytes;
    size_t control_reserve_frames;
    FlatTunnelWsRelayCallbacks callbacks;
    void *callback_context;
} FlatTunnelWsRelayConfig;

typedef struct FlatTunnelWsRelayStats {
    size_t active_peers;
    size_t pending_upgrades;
    size_t rejected_connections;
    uint64_t next_peer_id;
    size_t queued_bytes;
    size_t queued_frames;
    uint64_t backpressure_events;
    size_t queued_control_bytes;
    size_t queued_control_frames;
    size_t tcp_channels;
    size_t tcp_buffered_bytes;
    size_t udp_sockets;
    size_t udp_pending_bytes;
} FlatTunnelWsRelayStats;

/* Starts a native WebSocket listener. A port of zero asks the OS for an
 * ephemeral port, returned in out_bound_port. All callbacks and poll/send/
 * close operations are serialized on one host event loop. Callbacks must not
 * destroy the relay or re-enter relay methods; defer such work. */
int flat_tunnel_ws_relay_start(const char *host, uint16_t port,
                               const FlatTunnelWsRelayConfig *config,
                               FlatTunnelWsRelay **out_relay,
                               uint16_t *out_bound_port,
                               char *error, size_t error_capacity);
/* Drives accept, incremental HTTP upgrades and active peer reads. timeout_ms
 * is 0 for nonblocking, positive to wait for listener readiness, or -1. The
 * call processes a bounded amount of work and returns 0=work, 1=idle, -1=fatal. */
int flat_tunnel_ws_relay_poll(FlatTunnelWsRelay *relay, long timeout_ms,
                              char *error, size_t error_capacity);
/* Queues one operation for incremental nonblocking transmission. Returns 0
 * when queued, -2 when bounded queue capacity is exhausted, and -1 on error.
 * Queue saturation does not disconnect the peer; the caller may retry later. */
int flat_tunnel_ws_relay_send(FlatTunnelWsRelay *relay, uint64_t peer_id,
                              const FlatTunnelMessage *message);
int flat_tunnel_ws_relay_close_peer(FlatTunnelWsRelay *relay, uint64_t peer_id);
/* Attach a borrowed native tunnel bridge. The relay routes authenticated TCP
 * and configured UDP operations to it, drives its poll from relay_poll(), and
 * notifies it before peer teardown. The bridge must outlive the attachment.
 * Detach before destroying it. */
int flat_tunnel_ws_relay_attach_tcp_bridge(FlatTunnelWsRelay *relay,
                                           FlatTunnelTcpBridge *bridge);
void flat_tunnel_ws_relay_detach_tcp_bridge(FlatTunnelWsRelay *relay);
/* Ready-to-use FlatTunnelTcpBridgeCallbacks.send_message adapter. Pass the
 * relay as callback_context when creating the bridge. */
int flat_tunnel_ws_relay_tcp_bridge_send(void *context, uint64_t peer_id,
                                         const FlatTunnelMessage *message);
void flat_tunnel_ws_relay_get_stats(const FlatTunnelWsRelay *relay,
                                    FlatTunnelWsRelayStats *out_stats);
void flat_tunnel_ws_relay_stop(FlatTunnelWsRelay *relay);
void flat_tunnel_ws_relay_destroy(FlatTunnelWsRelay *relay);

#ifdef __cplusplus
}
#endif
#endif
