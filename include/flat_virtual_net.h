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

typedef struct FlatVirtualNet FlatVirtualNet;
typedef void (*FlatVirtualNetUdpNotify)(void *user, uint64_t socket_id);

typedef struct FlatVirtualNetConfig {
    size_t max_endpoints;
    size_t max_queued_datagrams_per_endpoint;
    size_t max_queued_bytes_per_endpoint;
    uint16_t ephemeral_port_first;
    uint16_t ephemeral_port_last;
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
    FLAT_VIRTUAL_NET_CAPACITY = -6
} FlatVirtualNetResult;

/* A virtual network is owned by one serialized event loop. It is intentionally
 * transport-only: callers own runtime handles, source IDs and event delivery.
 * Multiple runtimes can share one instance to communicate in the same virtual LAN. */
FlatVirtualNet *flat_virtual_net_create(const FlatVirtualNetConfig *config);
int flat_virtual_net_destroy(FlatVirtualNet *network);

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

#ifdef __cplusplus
}
#endif
#endif
