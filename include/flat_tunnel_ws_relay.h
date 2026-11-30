#ifndef FLAT_TUNNEL_WS_RELAY_H
#define FLAT_TUNNEL_WS_RELAY_H

#include "flat_tunnel_ws_native.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelWsRelay FlatTunnelWsRelay;

typedef struct FlatTunnelWsRelayCallbacks {
    FlatTunnelAuthVerify verify_auth;
    void (*on_peer_open)(void *context, uint64_t peer_id);
    void (*on_peer_message)(void *context, uint64_t peer_id,
                            const FlatTunnelMessage *message);
    void (*on_peer_close)(void *context, uint64_t peer_id);
    void (*on_peer_error)(void *context, uint64_t peer_id, int code,
                          const char *message);
} FlatTunnelWsRelayCallbacks;

typedef struct FlatTunnelWsRelayConfig {
    int backlog;
    size_t max_peers;
    size_t max_pending_upgrades;
    size_t max_frame_bytes;
    FlatTunnelWsRelayCallbacks callbacks;
    void *callback_context;
} FlatTunnelWsRelayConfig;

typedef struct FlatTunnelWsRelayStats {
    size_t active_peers;
    size_t pending_upgrades;
    size_t rejected_connections;
    uint64_t next_peer_id;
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
int flat_tunnel_ws_relay_send(FlatTunnelWsRelay *relay, uint64_t peer_id,
                              const FlatTunnelMessage *message);
int flat_tunnel_ws_relay_close_peer(FlatTunnelWsRelay *relay, uint64_t peer_id);
void flat_tunnel_ws_relay_get_stats(const FlatTunnelWsRelay *relay,
                                    FlatTunnelWsRelayStats *out_stats);
void flat_tunnel_ws_relay_stop(FlatTunnelWsRelay *relay);
void flat_tunnel_ws_relay_destroy(FlatTunnelWsRelay *relay);

#ifdef __cplusplus
}
#endif
#endif
