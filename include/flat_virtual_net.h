#ifndef FLAT_VIRTUAL_NET_H
#define FLAT_VIRTUAL_NET_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLAT_VIRTUAL_NET_HOST_MAX 255u
#define FLAT_VIRTUAL_NET_UDP_MAX_PAYLOAD 65507u
#define FLAT_VIRTUAL_NET_DEFAULT_MAX_ENDPOINTS 1024u
#define FLAT_VIRTUAL_NET_DEFAULT_QUEUE_DATAGRAMS 256u
#define FLAT_VIRTUAL_NET_DEFAULT_QUEUE_BYTES (1024u * 1024u)
#define FLAT_VIRTUAL_NET_DEFAULT_TCP_BACKLOG 16u
#define FLAT_VIRTUAL_NET_DEFAULT_MAX_TCP_BACKLOG 1024u
#define FLAT_VIRTUAL_NET_DEFAULT_TCP_QUEUE_BYTES_TOTAL (16u * 1024u * 1024u)

typedef struct FlatVirtualNet FlatVirtualNet;
typedef void (*FlatVirtualNetUdpNotify)(void *user, uint64_t socket_id);
typedef void (*FlatVirtualNetTcpNotify)(void *user, uint64_t handle_id);

typedef struct FlatVirtualNetStats {
    size_t udp_endpoints;
    size_t udp_queued_datagrams;
    size_t udp_queued_bytes;
    size_t tcp_listeners;
    size_t tcp_peers;
    size_t tcp_pending_accepts;
    size_t tcp_queued_bytes;
    uint64_t udp_backpressure_events;
    uint64_t tcp_backpressure_events;
    size_t limit_endpoints;
    size_t limit_udp_datagrams_per_endpoint;
    size_t limit_udp_bytes_per_endpoint;
    size_t limit_tcp_bytes_per_peer;
    size_t limit_tcp_bytes_total;
    size_t limit_tcp_backlog;
} FlatVirtualNetStats;

typedef struct FlatVirtualNetConfig {
    size_t max_endpoints;
    size_t max_queued_datagrams_per_endpoint;
    size_t max_queued_bytes_per_endpoint;
    uint16_t ephemeral_port_first;
    uint16_t ephemeral_port_last;
    size_t max_tcp_queued_bytes_per_peer; /* default 1 MiB */
    size_t max_tcp_queued_bytes_total;    /* default 16 MiB */
    size_t max_tcp_backlog;               /* zero selects compatibility ceiling 1024 */
} FlatVirtualNetConfig;

typedef enum FlatVirtualNetResult {
    FLAT_VIRTUAL_NET_OK = 0,
    FLAT_VIRTUAL_NET_EMPTY = 1,
    FLAT_VIRTUAL_NET_BACKPRESSURE = 2,
    FLAT_VIRTUAL_NET_INVALID = -1,
    FLAT_VIRTUAL_NET_NOT_FOUND = -2,
    FLAT_VIRTUAL_NET_ADDRESS_IN_USE = -3,
    FLAT_VIRTUAL_NET_NO_ROUTE = -4,
    FLAT_VIRTUAL_NET_TRUNCATED = -5,
    FLAT_VIRTUAL_NET_CAPACITY = -6,
    FLAT_VIRTUAL_NET_EOF = 3,
    FLAT_VIRTUAL_NET_CLOSED = 4
} FlatVirtualNetResult;

/* A virtual network is owned by one serialized event loop. It is intentionally
 * transport-only: callers own runtime handles, source IDs and event delivery.
 * Multiple runtimes can share one instance to communicate in the same virtual LAN. */
FlatVirtualNet *flat_virtual_net_create(const FlatVirtualNetConfig *config);
int flat_virtual_net_destroy(FlatVirtualNet *network);
/* Snapshot current resource usage and cumulative backpressure counts. */
int flat_virtual_net_get_stats(const FlatVirtualNet *network, FlatVirtualNetStats *out_stats);

/* Bind host/port. "*" and "0.0.0.0" bind all virtual IPv4 hosts. Port zero
 * allocates from the configured ephemeral range. Host names are logical labels;
 * this module does not perform DNS or access operating-system sockets. */
int flat_virtual_net_udp_bind(FlatVirtualNet *network, const char *host,
                              uint16_t port, uint64_t *out_socket_id,
                              uint16_t *out_bound_port);

/* Send exactly one datagram. Zero-length datagrams are valid and consume one
 * queue slot. Return BACKPRESSURE without accepting the datagram when the
 * destination queue is full. */
/* Register an endpoint notification. The callback runs synchronously after a
 * datagram is queued and may drain the endpoint. Passing NULL disables it. */
int flat_virtual_net_udp_set_notify(FlatVirtualNet *network, uint64_t socket_id,
                                    FlatVirtualNetUdpNotify notify, void *user);

int flat_virtual_net_udp_send_to(FlatVirtualNet *network, uint64_t socket_id,
                                 const char *host, uint16_t port,
                                 const void *data, size_t length);

/* Receive one complete datagram. EMPTY means no queued datagram. TRUNCATED
 * means the datagram was consumed and discarded; out_length reports its full
 * size. Remote host/port identify the sending endpoint. */
/* Non-consuming read of the head datagram, followed by explicit consume. This
 * lets event adapters preserve packets when downstream queues apply backpressure. */
int flat_virtual_net_udp_peek(FlatVirtualNet *network, uint64_t socket_id,
                              void *buffer, size_t capacity, size_t *out_length,
                              char *remote_host, size_t remote_host_capacity,
                              uint16_t *out_remote_port);
int flat_virtual_net_udp_consume(FlatVirtualNet *network, uint64_t socket_id);

int flat_virtual_net_udp_receive_from(FlatVirtualNet *network, uint64_t socket_id,
                                      void *buffer, size_t capacity,
                                      size_t *out_length, char *remote_host,
                                      size_t remote_host_capacity,
                                      uint16_t *out_remote_port);

int flat_virtual_net_udp_close(FlatVirtualNet *network, uint64_t socket_id);
int flat_virtual_net_udp_pending(const FlatVirtualNet *network,
                                 uint64_t socket_id, size_t *out_datagrams,
                                 size_t *out_bytes);


/* Virtual TCP is a byte stream. Listener and peer handles are private to the
 * shared FlatVirtualNet. A successful send accepts the entire byte range;
 * BACKPRESSURE accepts none of it. All operations/callbacks run on the same
 * serialized event loop as virtual UDP.
 *
 * tcp_peek returns OK with up to capacity bytes, EMPTY when no bytes are
 * available yet, EOF after the peer half-closes its write side and all queued
 * bytes have been consumed, or CLOSED after an abortive peer close. The caller
 * must call tcp_consume only after downstream delivery accepts the peeked bytes.
 * tcp_shutdown_write preserves already queued bytes and signals EOF after them.
 * tcp_close is abortive and discards unread bytes at the remote peer. Stopping
 * a listener rejects new connects and closes pending, not-yet-accepted peers;
 * already accepted peers remain alive. Stopped listener state is retained in
 * a bounded 64-ID history; older stopped IDs eventually become unknown.
 */
int flat_virtual_net_tcp_listen(FlatVirtualNet *network, const char *host,
                                uint16_t port, size_t backlog,
                                uint64_t *out_listener_id,
                                uint16_t *out_bound_port);
int flat_virtual_net_tcp_listener_set_notify(FlatVirtualNet *network,
                                             uint64_t listener_id,
                                             FlatVirtualNetTcpNotify notify,
                                             void *user);
int flat_virtual_net_tcp_connect(FlatVirtualNet *network, const char *client_host,
                                 const char *remote_host, uint16_t remote_port,
                                 uint64_t *out_peer_id, uint16_t *out_local_port);
int flat_virtual_net_tcp_accept(FlatVirtualNet *network, uint64_t listener_id,
                                uint64_t *out_peer_id,
                                char *local_host, size_t local_host_capacity,
                                uint16_t *out_local_port,
                                char *remote_host, size_t remote_host_capacity,
                                uint16_t *out_remote_port);
int flat_virtual_net_tcp_peer_set_notify(FlatVirtualNet *network,
                                         uint64_t peer_id,
                                         FlatVirtualNetTcpNotify notify,
                                         void *user);
int flat_virtual_net_tcp_send(FlatVirtualNet *network, uint64_t peer_id,
                              const void *data, size_t length);
int flat_virtual_net_tcp_peek(FlatVirtualNet *network, uint64_t peer_id,
                              void *buffer, size_t capacity,
                              size_t *out_length);
int flat_virtual_net_tcp_consume(FlatVirtualNet *network, uint64_t peer_id,
                                 size_t length);
int flat_virtual_net_tcp_shutdown_write(FlatVirtualNet *network, uint64_t peer_id);
int flat_virtual_net_tcp_close(FlatVirtualNet *network, uint64_t peer_id);
int flat_virtual_net_tcp_stop(FlatVirtualNet *network, uint64_t listener_id);
/* listener state: 0=unknown, 1=listening, 2=stopped.
 * peer state: 0=unknown, 1=open, 2=read-EOF, 3=write-shutdown,
 * 4=peer-closed. */
int flat_virtual_net_tcp_listener_state(const FlatVirtualNet *network,
                                        uint64_t listener_id);
int flat_virtual_net_tcp_peer_state(const FlatVirtualNet *network,
                                    uint64_t peer_id);
int flat_virtual_net_tcp_pending_accepts(const FlatVirtualNet *network,
                                         uint64_t listener_id,
                                         size_t *out_pending);

#ifdef __cplusplus
}
#endif
#endif
