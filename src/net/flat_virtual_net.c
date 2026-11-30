#include "flat_virtual_net.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct FlatVirtualDatagram {
    struct FlatVirtualDatagram *next;
    size_t length;
    uint16_t remote_port;
    char remote_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    unsigned char data[];
} FlatVirtualDatagram;

typedef struct FlatVirtualTcpPeer FlatVirtualTcpPeer;
typedef struct FlatVirtualTcpListener FlatVirtualTcpListener;

typedef struct FlatVirtualTcpPeer {
    uint64_t id;
    struct FlatVirtualTcpPeer *next;
    struct FlatVirtualTcpPeer *peer;
    struct FlatVirtualTcpPeer *accept_next;
    uint16_t local_port, remote_port;
    char local_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    char remote_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    unsigned char *incoming;
    size_t incoming_capacity, incoming_limit, incoming_head, incoming_length;
    int write_closed, peer_eof, peer_closed, closed, accepted;
    FlatVirtualNetTcpNotify notify;
    void *notify_user;
} FlatVirtualTcpPeer;

typedef struct FlatVirtualTcpListener {
    uint64_t id;
    struct FlatVirtualTcpListener *next;
    uint16_t port;
    char host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    int wildcard, active;
    size_t backlog, pending_count;
    FlatVirtualTcpPeer *pending_head, *pending_tail;
    FlatVirtualNetTcpNotify notify;
    void *notify_user;
} FlatVirtualTcpListener;

/* Keep a small bounded history so listener_state() can report STOPPED after
 * the listener's resources have been released. This avoids retaining one
 * heap object per listener ever created during a long-running browser session. */
#define FLAT_VIRTUAL_TCP_STOPPED_HISTORY 64u

typedef struct FlatVirtualEndpoint {
    uint64_t id;
    uint16_t port;
    int wildcard;
    char host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    FlatVirtualDatagram *head;
    FlatVirtualDatagram *tail;
    size_t queued_datagrams;
    size_t queued_bytes;
    int active;
    FlatVirtualNetUdpNotify notify;
    void *notify_user;
} FlatVirtualEndpoint;

struct FlatVirtualNet {
    FlatVirtualNetConfig config;
    FlatVirtualEndpoint *endpoints;
    size_t endpoint_count;
    uint64_t next_socket_id;
    uint16_t next_ephemeral_port;
    uint16_t next_tcp_ephemeral_port;
    FlatVirtualTcpListener *tcp_listeners;
    FlatVirtualTcpPeer *tcp_peers;
    size_t tcp_handle_count;
    size_t tcp_queued_bytes;
    uint64_t udp_backpressure_events;
    uint64_t tcp_backpressure_events;
    uint64_t tcp_stopped_listener_ids[FLAT_VIRTUAL_TCP_STOPPED_HISTORY];
    size_t tcp_stopped_listener_next;
};

static int host_equal(const char *a, const char *b) {
    unsigned char ca, cb;
    if (!a || !b) return 0;
    while (*a && *b) {
        ca = (unsigned char)*a++;
        cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) return 0;
    }
    return *a == '\0' && *b == '\0';
}

static int host_valid(const char *host) {
    size_t n;
    if (!host) return 0;
    n = strlen(host);
    if (n == 0 || n > FLAT_VIRTUAL_NET_HOST_MAX) return 0;
    return 1;
}

static FlatVirtualEndpoint *find_endpoint(FlatVirtualNet *network, uint64_t id) {
    size_t i;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        FlatVirtualEndpoint *endpoint = &network->endpoints[i];
        if (endpoint->active && endpoint->id == id) return endpoint;
    }
    return NULL;
}

static const FlatVirtualEndpoint *find_endpoint_const(const FlatVirtualNet *network,
                                                        uint64_t id) {
    size_t i;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        const FlatVirtualEndpoint *endpoint = &network->endpoints[i];
        if (endpoint->active && endpoint->id == id) return endpoint;
    }
    return NULL;
}

static int endpoint_conflicts(const FlatVirtualEndpoint *endpoint,
                              const char *host, int wildcard, uint16_t port) {
    if (!endpoint->active || endpoint->port != port) return 0;
    return endpoint->wildcard || wildcard || host_equal(endpoint->host, host);
}

static FlatVirtualEndpoint *find_destination(FlatVirtualNet *network,
                                              const char *host, uint16_t port) {
    FlatVirtualEndpoint *wildcard = NULL;
    size_t i;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        FlatVirtualEndpoint *endpoint = &network->endpoints[i];
        if (!endpoint->active || endpoint->port != port) continue;
        if (!endpoint->wildcard && host_equal(endpoint->host, host)) return endpoint;
        if (endpoint->wildcard) wildcard = endpoint;
    }
    return wildcard;
}

static int port_available(const FlatVirtualNet *network, const char *host,
                          int wildcard, uint16_t port) {
    size_t i;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        if (endpoint_conflicts(&network->endpoints[i], host, wildcard, port))
            return 0;
    }
    return 1;
}

static int allocate_ephemeral(FlatVirtualNet *network, const char *host,
                              int wildcard, uint16_t *out_port) {
    uint32_t first = network->config.ephemeral_port_first;
    uint32_t last = network->config.ephemeral_port_last;
    uint32_t count = last - first + 1u;
    uint32_t i;
    uint32_t candidate = network->next_ephemeral_port;
    for (i = 0; i < count; ++i) {
        if (candidate < first || candidate > last) candidate = first;
        if (port_available(network, host, wildcard, (uint16_t)candidate)) {
            *out_port = (uint16_t)candidate;
            candidate++;
            if (candidate > last) candidate = first;
            network->next_ephemeral_port = (uint16_t)candidate;
            return 0;
        }
        candidate++;
    }
    return -1;
}

FlatVirtualNet *flat_virtual_net_create(const FlatVirtualNetConfig *config) {
    FlatVirtualNet *network;
    FlatVirtualNetConfig selected;
    memset(&selected, 0, sizeof selected);
    if (config) selected = *config;
    if (!selected.max_endpoints) selected.max_endpoints = FLAT_VIRTUAL_NET_DEFAULT_MAX_ENDPOINTS;
    if (!selected.max_queued_datagrams_per_endpoint)
        selected.max_queued_datagrams_per_endpoint = FLAT_VIRTUAL_NET_DEFAULT_QUEUE_DATAGRAMS;
    if (!selected.max_queued_bytes_per_endpoint)
        selected.max_queued_bytes_per_endpoint = FLAT_VIRTUAL_NET_DEFAULT_QUEUE_BYTES;
    if (!selected.max_tcp_queued_bytes_per_peer)
        selected.max_tcp_queued_bytes_per_peer = FLAT_VIRTUAL_NET_DEFAULT_QUEUE_BYTES;
    if (!selected.max_tcp_queued_bytes_total)
        selected.max_tcp_queued_bytes_total = FLAT_VIRTUAL_NET_DEFAULT_TCP_QUEUE_BYTES_TOTAL;
    if (!selected.max_tcp_backlog)
        selected.max_tcp_backlog = FLAT_VIRTUAL_NET_DEFAULT_MAX_TCP_BACKLOG; /* preserve explicit API backlog unless host config caps it */
    if (!selected.ephemeral_port_first) selected.ephemeral_port_first = 49152;
    if (!selected.ephemeral_port_last) selected.ephemeral_port_last = 65535;
    if (selected.ephemeral_port_first == 0 ||
        selected.ephemeral_port_first > selected.ephemeral_port_last ||
        selected.max_endpoints > 65536u ||
        selected.max_queued_datagrams_per_endpoint > 1048576u ||
        selected.max_queued_bytes_per_endpoint > 64u * 1024u * 1024u ||
        selected.max_tcp_queued_bytes_per_peer > 64u * 1024u * 1024u ||
        selected.max_tcp_queued_bytes_total > 256u * 1024u * 1024u ||
        selected.max_tcp_backlog > 1024u)
        return NULL;
    network = (FlatVirtualNet *)calloc(1, sizeof *network);
    if (!network) return NULL;
    network->endpoints = (FlatVirtualEndpoint *)calloc(selected.max_endpoints,
                                                        sizeof *network->endpoints);
    if (!network->endpoints) { free(network); return NULL; }
    network->config = selected;
    network->next_socket_id = 1;
    network->next_ephemeral_port = selected.ephemeral_port_first;
    network->next_tcp_ephemeral_port = selected.ephemeral_port_first;
    return network;
}

static void stats_add_size(size_t *value, size_t add) {
    if (SIZE_MAX - *value < add) *value = SIZE_MAX;
    else *value += add;
}

int flat_virtual_net_get_stats(const FlatVirtualNet *network,
                               FlatVirtualNetStats *out_stats) {
    size_t i;
    const FlatVirtualTcpListener *listener;
    const FlatVirtualTcpPeer *peer;
    if (!network || !out_stats) return FLAT_VIRTUAL_NET_INVALID;
    memset(out_stats, 0, sizeof *out_stats);
    out_stats->limit_endpoints = network->config.max_endpoints;
    out_stats->limit_udp_datagrams_per_endpoint =
        network->config.max_queued_datagrams_per_endpoint;
    out_stats->limit_udp_bytes_per_endpoint = network->config.max_queued_bytes_per_endpoint;
    out_stats->limit_tcp_bytes_per_peer = network->config.max_tcp_queued_bytes_per_peer;
    out_stats->limit_tcp_bytes_total = network->config.max_tcp_queued_bytes_total;
    out_stats->limit_tcp_backlog = network->config.max_tcp_backlog;
    out_stats->udp_backpressure_events = network->udp_backpressure_events;
    out_stats->tcp_backpressure_events = network->tcp_backpressure_events;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        const FlatVirtualEndpoint *endpoint = &network->endpoints[i];
        if (!endpoint->active) continue;
        out_stats->udp_endpoints++;
        stats_add_size(&out_stats->udp_queued_datagrams, endpoint->queued_datagrams);
        stats_add_size(&out_stats->udp_queued_bytes, endpoint->queued_bytes);
    }
    for (listener = network->tcp_listeners; listener; listener = listener->next) {
        if (listener->active) out_stats->tcp_listeners++;
        stats_add_size(&out_stats->tcp_pending_accepts, listener->pending_count);
    }
    for (peer = network->tcp_peers; peer; peer = peer->next) {
        if (!peer->closed) out_stats->tcp_peers++;
    }
    out_stats->tcp_queued_bytes = network->tcp_queued_bytes;
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_destroy(FlatVirtualNet *network) {
    size_t i;
    if (!network) return FLAT_VIRTUAL_NET_INVALID;
    for (i = 0; i < network->config.max_endpoints; ++i) {
        FlatVirtualDatagram *packet = network->endpoints[i].head;
        while (packet) {
            FlatVirtualDatagram *next = packet->next;
            free(packet);
            packet = next;
        }
    }
    {
        FlatVirtualTcpPeer *peer = network->tcp_peers;
        while (peer) {
            FlatVirtualTcpPeer *next = peer->next;
            free(peer->incoming);
            free(peer);
            peer = next;
        }
    }
    {
        FlatVirtualTcpListener *listener = network->tcp_listeners;
        while (listener) {
            FlatVirtualTcpListener *next = listener->next;
            free(listener);
            listener = next;
        }
    }
    free(network->endpoints);
    free(network);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_bind(FlatVirtualNet *network, const char *host,
                              uint16_t port, uint64_t *out_socket_id,
                              uint16_t *out_bound_port) {
    size_t i;
    int wildcard;
    uint16_t selected_port = port;
    FlatVirtualEndpoint *slot = NULL;
    if (out_socket_id) *out_socket_id = 0;
    if (out_bound_port) *out_bound_port = 0;
    if (!network || !host_valid(host) || !out_socket_id || !out_bound_port)
        return FLAT_VIRTUAL_NET_INVALID;
    wildcard = host_equal(host, "*") || host_equal(host, "0.0.0.0");
    if (port == 0) {
        if (allocate_ephemeral(network, host, wildcard, &selected_port) != 0)
            return FLAT_VIRTUAL_NET_CAPACITY;
    } else if (!port_available(network, host, wildcard, port)) {
        return FLAT_VIRTUAL_NET_ADDRESS_IN_USE;
    }
    for (i = 0; i < network->config.max_endpoints; ++i) {
        if (!network->endpoints[i].active) { slot = &network->endpoints[i]; break; }
    }
    if (!slot) return FLAT_VIRTUAL_NET_CAPACITY;
    if (network->next_socket_id == 0) return FLAT_VIRTUAL_NET_CAPACITY;
    memset(slot, 0, sizeof *slot);
    slot->id = network->next_socket_id++;
    slot->port = selected_port;
    slot->wildcard = wildcard;
    if (wildcard) strcpy(slot->host, "0.0.0.0");
    else strcpy(slot->host, host);
    slot->active = 1;
    network->endpoint_count++;
    *out_socket_id = slot->id;
    *out_bound_port = selected_port;
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_set_notify(FlatVirtualNet *network, uint64_t socket_id,
                                    FlatVirtualNetUdpNotify notify, void *user) {
    FlatVirtualEndpoint *endpoint;
    if (!network || !socket_id) return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    endpoint->notify = notify;
    endpoint->notify_user = user;
    if (notify && endpoint->head) notify(user, socket_id);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_send_to(FlatVirtualNet *network, uint64_t socket_id,
                                 const char *host, uint16_t port,
                                 const void *data, size_t length) {
    FlatVirtualEndpoint *source, *destination;
    FlatVirtualDatagram *packet;
    const char *source_host;
    if (!network || !socket_id || !host_valid(host) || port == 0 ||
        (length && !data) || length > FLAT_VIRTUAL_NET_UDP_MAX_PAYLOAD)
        return FLAT_VIRTUAL_NET_INVALID;
    source = find_endpoint(network, socket_id);
    if (!source) return FLAT_VIRTUAL_NET_NOT_FOUND;
    destination = find_destination(network, host, port);
    if (!destination) return FLAT_VIRTUAL_NET_NO_ROUTE;
    if (destination->queued_datagrams >= network->config.max_queued_datagrams_per_endpoint ||
        length > network->config.max_queued_bytes_per_endpoint -
                 (destination->queued_bytes > network->config.max_queued_bytes_per_endpoint
                      ? network->config.max_queued_bytes_per_endpoint
                      : destination->queued_bytes))
    {
        if (network->udp_backpressure_events != UINT64_MAX)
            network->udp_backpressure_events++;
        return FLAT_VIRTUAL_NET_BACKPRESSURE;
    }
    if (length > (size_t)-1 - sizeof *packet) return FLAT_VIRTUAL_NET_INVALID;
    packet = (FlatVirtualDatagram *)malloc(sizeof *packet + length);
    if (!packet) return FLAT_VIRTUAL_NET_CAPACITY;
    memset(packet, 0, sizeof *packet);
    packet->length = length;
    packet->remote_port = source->port;
    source_host = source->wildcard ? "127.0.0.1" : source->host;
    strcpy(packet->remote_host, source_host);
    if (length) memcpy(packet->data, data, length);
    if (destination->tail) destination->tail->next = packet;
    else destination->head = packet;
    destination->tail = packet;
    destination->queued_datagrams++;
    destination->queued_bytes += length;
    if (destination->notify) destination->notify(destination->notify_user, destination->id);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_peek(FlatVirtualNet *network, uint64_t socket_id,
                              void *buffer, size_t capacity, size_t *out_length,
                              char *remote_host, size_t remote_host_capacity,
                              uint16_t *out_remote_port) {
    FlatVirtualEndpoint *endpoint;
    FlatVirtualDatagram *packet;
    if (out_length) *out_length = 0;
    if (out_remote_port) *out_remote_port = 0;
    if (!network || !socket_id || !out_length || !remote_host ||
        !remote_host_capacity || !out_remote_port || (capacity && !buffer))
        return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    packet = endpoint->head;
    if (!packet) return FLAT_VIRTUAL_NET_EMPTY;
    *out_length = packet->length;
    *out_remote_port = packet->remote_port;
    if (strlen(packet->remote_host) + 1u > remote_host_capacity ||
        packet->length > capacity) return FLAT_VIRTUAL_NET_TRUNCATED;
    strcpy(remote_host, packet->remote_host);
    if (packet->length) memcpy(buffer, packet->data, packet->length);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_consume(FlatVirtualNet *network, uint64_t socket_id) {
    FlatVirtualEndpoint *endpoint;
    FlatVirtualDatagram *packet;
    if (!network || !socket_id) return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    packet = endpoint->head;
    if (!packet) return FLAT_VIRTUAL_NET_EMPTY;
    endpoint->head = packet->next;
    if (!endpoint->head) endpoint->tail = NULL;
    endpoint->queued_datagrams--;
    endpoint->queued_bytes -= packet->length;
    free(packet);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_receive_from(FlatVirtualNet *network, uint64_t socket_id,
                                      void *buffer, size_t capacity,
                                      size_t *out_length, char *remote_host,
                                      size_t remote_host_capacity,
                                      uint16_t *out_remote_port) {
    FlatVirtualEndpoint *endpoint;
    FlatVirtualDatagram *packet;
    int result = FLAT_VIRTUAL_NET_OK;
    if (out_length) *out_length = 0;
    if (out_remote_port) *out_remote_port = 0;
    if (!network || !socket_id || !out_length || !remote_host ||
        remote_host_capacity == 0 || !out_remote_port || (capacity && !buffer))
        return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    packet = endpoint->head;
    if (!packet) return FLAT_VIRTUAL_NET_EMPTY;
    endpoint->head = packet->next;
    if (!endpoint->head) endpoint->tail = NULL;
    endpoint->queued_datagrams--;
    endpoint->queued_bytes -= packet->length;
    *out_length = packet->length;
    *out_remote_port = packet->remote_port;
    if (strlen(packet->remote_host) + 1u > remote_host_capacity) {
        result = FLAT_VIRTUAL_NET_TRUNCATED;
    } else {
        strcpy(remote_host, packet->remote_host);
        if (packet->length > capacity) {
            result = FLAT_VIRTUAL_NET_TRUNCATED;
        } else if (packet->length) {
            memcpy(buffer, packet->data, packet->length);
        }
    }
    free(packet);
    return result;
}

int flat_virtual_net_udp_close(FlatVirtualNet *network, uint64_t socket_id) {
    FlatVirtualEndpoint *endpoint;
    FlatVirtualDatagram *packet;
    if (!network || !socket_id) return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    packet = endpoint->head;
    while (packet) {
        FlatVirtualDatagram *next = packet->next;
        free(packet);
        packet = next;
    }
    memset(endpoint, 0, sizeof *endpoint);
    network->endpoint_count--;
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_udp_pending(const FlatVirtualNet *network,
                                 uint64_t socket_id, size_t *out_datagrams,
                                 size_t *out_bytes) {
    const FlatVirtualEndpoint *endpoint;
    if (out_datagrams) *out_datagrams = 0;
    if (out_bytes) *out_bytes = 0;
    if (!network || !socket_id || !out_datagrams || !out_bytes)
        return FLAT_VIRTUAL_NET_INVALID;
    endpoint = find_endpoint_const(network, socket_id);
    if (!endpoint) return FLAT_VIRTUAL_NET_NOT_FOUND;
    *out_datagrams = endpoint->queued_datagrams;
    *out_bytes = endpoint->queued_bytes;
    return FLAT_VIRTUAL_NET_OK;
}

/* ------------------------------ virtual TCP ------------------------------ */

static FlatVirtualTcpListener *tcp_find_listener(FlatVirtualNet *network,
                                                  uint64_t id) {
    FlatVirtualTcpListener *listener;
    for (listener = network ? network->tcp_listeners : NULL;
         listener; listener = listener->next)
        if (listener->id == id) return listener;
    return NULL;
}

static void tcp_remember_stopped_listener(FlatVirtualNet *network, uint64_t id) {
    if (!network || !id) return;
    network->tcp_stopped_listener_ids[network->tcp_stopped_listener_next] = id;
    network->tcp_stopped_listener_next =
        (network->tcp_stopped_listener_next + 1u) % FLAT_VIRTUAL_TCP_STOPPED_HISTORY;
}

static int tcp_was_recently_stopped(const FlatVirtualNet *network, uint64_t id) {
    size_t i;
    if (!network || !id) return 0;
    for (i = 0; i < FLAT_VIRTUAL_TCP_STOPPED_HISTORY; ++i)
        if (network->tcp_stopped_listener_ids[i] == id) return 1;
    return 0;
}

static void tcp_listener_unlink_free(FlatVirtualNet *network,
                                     FlatVirtualTcpListener *listener) {
    FlatVirtualTcpListener **link;
    if (!network || !listener) return;
    for (link = &network->tcp_listeners; *link; link = &(*link)->next) {
        if (*link == listener) {
            *link = listener->next;
            if (network->tcp_handle_count) network->tcp_handle_count--;
            break;
        }
    }
    tcp_remember_stopped_listener(network, listener->id);
    free(listener);
}

static FlatVirtualTcpPeer *tcp_find_peer(FlatVirtualNet *network, uint64_t id) {
    FlatVirtualTcpPeer *peer;
    for (peer = network ? network->tcp_peers : NULL; peer; peer = peer->next)
        if (peer->id == id) return peer;
    return NULL;
}

static int tcp_port_available(const FlatVirtualNet *network, const char *host,
                              int wildcard, uint16_t port) {
    const FlatVirtualTcpListener *listener;
    for (listener = network ? network->tcp_listeners : NULL;
         listener; listener = listener->next) {
        if (!listener->active || listener->port != port) continue;
        if (listener->wildcard || wildcard || host_equal(listener->host, host))
            return 0;
    }
    return 1;
}

static int tcp_client_tuple_available(const FlatVirtualNet *network,
                                      const char *local_host, uint16_t local_port,
                                      const char *remote_host, uint16_t remote_port) {
    const FlatVirtualTcpPeer *peer;
    for (peer = network ? network->tcp_peers : NULL; peer; peer = peer->next) {
        if (peer->closed || peer->local_port != local_port ||
            peer->remote_port != remote_port)
            continue;
        if (host_equal(peer->local_host, local_host) &&
            host_equal(peer->remote_host, remote_host))
            return 0;
    }
    return 1;
}

static int tcp_allocate_ephemeral(FlatVirtualNet *network, const char *host,
                                  int wildcard, const char *remote_host,
                                  uint16_t remote_port, uint16_t *out_port) {
    uint32_t first = network->config.ephemeral_port_first;
    uint32_t last = network->config.ephemeral_port_last;
    uint32_t count = last - first + 1u;
    uint32_t candidate = network->next_tcp_ephemeral_port;
    uint32_t i;
    for (i = 0; i < count; ++i) {
        if (candidate < first || candidate > last) candidate = first;
        if (tcp_port_available(network, host, wildcard, (uint16_t)candidate) &&
            (!remote_host || tcp_client_tuple_available(network, host,
                (uint16_t)candidate, remote_host, remote_port))) {
            *out_port = (uint16_t)candidate;
            candidate++;
            if (candidate > last) candidate = first;
            network->next_tcp_ephemeral_port = (uint16_t)candidate;
            return 0;
        }
        candidate++;
    }
    return -1;
}

static void tcp_peer_notify(FlatVirtualTcpPeer *peer) {
    if (peer && peer->notify && !peer->closed &&
        (peer->incoming_length || peer->peer_eof || peer->peer_closed))
        peer->notify(peer->notify_user, peer->id);
}

static void tcp_peer_unlink_free(FlatVirtualNet *network,
                                 FlatVirtualTcpPeer *peer) {
    FlatVirtualTcpPeer **link;
    if (!network || !peer) return;
    for (link = &network->tcp_peers; *link; link = &(*link)->next) {
        if (*link == peer) {
            *link = peer->next;
            if (network->tcp_handle_count) network->tcp_handle_count--;
            break;
        }
    }
    if (network->tcp_queued_bytes >= peer->incoming_length)
        network->tcp_queued_bytes -= peer->incoming_length;
    else
        network->tcp_queued_bytes = 0;
    free(peer->incoming);
    free(peer);
}

static FlatVirtualTcpPeer *tcp_peer_create(FlatVirtualNet *network,
                                            const char *local_host,
                                            uint16_t local_port,
                                            const char *remote_host,
                                            uint16_t remote_port) {
    FlatVirtualTcpPeer *peer;
    if (network->tcp_handle_count >= network->config.max_endpoints ||
        network->next_socket_id == 0 || network->next_socket_id == UINT64_MAX)
        return NULL;
    peer = (FlatVirtualTcpPeer *)calloc(1, sizeof *peer);
    if (!peer) return NULL;
    /* Allocate stream storage lazily: a large endpoint limit must not reserve
     * the full per-peer queue for every idle connection. */
    peer->incoming_limit = network->config.max_tcp_queued_bytes_per_peer;
    peer->id = network->next_socket_id++;
    peer->local_port = local_port;
    peer->remote_port = remote_port;
    strcpy(peer->local_host, local_host);
    strcpy(peer->remote_host, remote_host);
    peer->next = network->tcp_peers;
    network->tcp_peers = peer;
    network->tcp_handle_count++;
    return peer;
}

int flat_virtual_net_tcp_listen(FlatVirtualNet *network, const char *host,
                                uint16_t port, size_t backlog,
                                uint64_t *out_listener_id,
                                uint16_t *out_bound_port) {
    FlatVirtualTcpListener *listener;
    uint16_t selected_port = port;
    int wildcard;
    if (out_listener_id) *out_listener_id = 0;
    if (out_bound_port) *out_bound_port = 0;
    if (!network || !host_valid(host) || !out_listener_id || !out_bound_port)
        return FLAT_VIRTUAL_NET_INVALID;
    if (!backlog) backlog = FLAT_VIRTUAL_NET_DEFAULT_TCP_BACKLOG;
    if (backlog > network->config.max_tcp_backlog) backlog = network->config.max_tcp_backlog;
    if (backlog > network->config.max_endpoints) backlog = network->config.max_endpoints;
    if (!backlog) return FLAT_VIRTUAL_NET_CAPACITY;
    wildcard = host_equal(host, "*") || host_equal(host, "0.0.0.0");
    if (port == 0) {
        if (tcp_allocate_ephemeral(network, host, wildcard, NULL, 0,
                                   &selected_port) != 0)
            return FLAT_VIRTUAL_NET_CAPACITY;
    } else if (!tcp_port_available(network, host, wildcard, port)) {
        return FLAT_VIRTUAL_NET_ADDRESS_IN_USE;
    }
    if (network->tcp_handle_count >= network->config.max_endpoints ||
        network->next_socket_id == 0 || network->next_socket_id == UINT64_MAX)
        return FLAT_VIRTUAL_NET_CAPACITY;
    listener = (FlatVirtualTcpListener *)calloc(1, sizeof *listener);
    if (!listener) return FLAT_VIRTUAL_NET_CAPACITY;
    listener->id = network->next_socket_id++;
    listener->port = selected_port;
    listener->wildcard = wildcard;
    listener->backlog = backlog;
    listener->active = 1;
    strcpy(listener->host, wildcard ? "0.0.0.0" : host);
    listener->next = network->tcp_listeners;
    network->tcp_listeners = listener;
    network->tcp_handle_count++;
    *out_listener_id = listener->id;
    *out_bound_port = selected_port;
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_listener_set_notify(FlatVirtualNet *network,
                                             uint64_t listener_id,
                                             FlatVirtualNetTcpNotify notify,
                                             void *user) {
    FlatVirtualTcpListener *listener;
    if (!network || !listener_id) return FLAT_VIRTUAL_NET_INVALID;
    listener = tcp_find_listener(network, listener_id);
    if (!listener) return FLAT_VIRTUAL_NET_NOT_FOUND;
    listener->notify = notify;
    listener->notify_user = user;
    if (notify && listener->pending_count)
        notify(user, listener_id);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_connect(FlatVirtualNet *network, const char *client_host,
                                 const char *remote_host, uint16_t remote_port,
                                 uint64_t *out_peer_id, uint16_t *out_local_port) {
    FlatVirtualTcpListener *listener = NULL;
    FlatVirtualTcpPeer *client = NULL, *server = NULL;
    uint16_t client_port = 0;
    const char *server_local_host;
    const char *client_local_host;
    int wildcard;
    if (out_peer_id) *out_peer_id = 0;
    if (out_local_port) *out_local_port = 0;
    if (!network || !host_valid(client_host) || !host_valid(remote_host) ||
        !remote_port || !out_peer_id || !out_local_port)
        return FLAT_VIRTUAL_NET_INVALID;
    {
        FlatVirtualTcpListener *candidate;
        for (candidate = network->tcp_listeners; candidate; candidate = candidate->next) {
            if (!candidate->active || candidate->port != remote_port) continue;
            if (!candidate->wildcard && !host_equal(candidate->host, remote_host)) continue;
            listener = candidate;
            break;
        }
    }
    if (!listener) return FLAT_VIRTUAL_NET_NO_ROUTE;
    if (listener->pending_count >= listener->backlog)
        return FLAT_VIRTUAL_NET_BACKPRESSURE;
    wildcard = host_equal(client_host, "*") || host_equal(client_host, "0.0.0.0");
    client_local_host = wildcard ? "127.0.0.1" : client_host;
    if (tcp_allocate_ephemeral(network, client_local_host, 0, remote_host,
                               remote_port, &client_port) != 0)
        return FLAT_VIRTUAL_NET_CAPACITY;
    if (network->config.max_endpoints < 2u ||
        network->tcp_handle_count > network->config.max_endpoints - 2u ||
        network->next_socket_id == 0 || network->next_socket_id >= UINT64_MAX - 1u)
        return FLAT_VIRTUAL_NET_CAPACITY;
    server_local_host = listener->wildcard ? remote_host : listener->host;
    client = tcp_peer_create(network, client_local_host, client_port, remote_host, remote_port);
    if (!client) return FLAT_VIRTUAL_NET_CAPACITY;
    server = tcp_peer_create(network, server_local_host, listener->port,
                             client_local_host, client_port);
    if (!server) {
        tcp_peer_unlink_free(network, client);
        return FLAT_VIRTUAL_NET_CAPACITY;
    }
    client->peer = server;
    server->peer = client;
    server->accept_next = NULL;
    if (listener->pending_tail) listener->pending_tail->accept_next = server;
    else listener->pending_head = server;
    listener->pending_tail = server;
    listener->pending_count++;
    *out_peer_id = client->id;
    *out_local_port = client_port;
    if (listener->notify) listener->notify(listener->notify_user, listener->id);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_accept(FlatVirtualNet *network, uint64_t listener_id,
                                uint64_t *out_peer_id,
                                char *local_host, size_t local_host_capacity,
                                uint16_t *out_local_port,
                                char *remote_host, size_t remote_host_capacity,
                                uint16_t *out_remote_port) {
    FlatVirtualTcpListener *listener;
    FlatVirtualTcpPeer *peer;
    if (out_peer_id) *out_peer_id = 0;
    if (out_local_port) *out_local_port = 0;
    if (out_remote_port) *out_remote_port = 0;
    if (!network || !listener_id || !out_peer_id || !local_host ||
        !local_host_capacity || !out_local_port || !remote_host ||
        !remote_host_capacity || !out_remote_port)
        return FLAT_VIRTUAL_NET_INVALID;
    listener = tcp_find_listener(network, listener_id);
    if (!listener)
        return tcp_was_recently_stopped(network, listener_id)
            ? FLAT_VIRTUAL_NET_EMPTY : FLAT_VIRTUAL_NET_NOT_FOUND;
    peer = listener->pending_head;
    if (!peer) return FLAT_VIRTUAL_NET_EMPTY;
    if (strlen(peer->local_host) + 1u > local_host_capacity ||
        strlen(peer->remote_host) + 1u > remote_host_capacity)
        return FLAT_VIRTUAL_NET_TRUNCATED;
    listener->pending_head = peer->accept_next;
    if (!listener->pending_head) listener->pending_tail = NULL;
    if (listener->pending_count) listener->pending_count--;
    peer->accept_next = NULL;
    peer->accepted = 1;
    strcpy(local_host, peer->local_host);
    strcpy(remote_host, peer->remote_host);
    *out_local_port = peer->local_port;
    *out_remote_port = peer->remote_port;
    *out_peer_id = peer->id;
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_peer_set_notify(FlatVirtualNet *network,
                                         uint64_t peer_id,
                                         FlatVirtualNetTcpNotify notify,
                                         void *user) {
    FlatVirtualTcpPeer *peer;
    if (!network || !peer_id) return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    peer->notify = notify;
    peer->notify_user = user;
    if (notify) tcp_peer_notify(peer);
    return FLAT_VIRTUAL_NET_OK;
}

static int tcp_peer_reserve(FlatVirtualTcpPeer *peer, size_t wanted) {
    unsigned char *storage;
    size_t capacity, first;
    if (wanted <= peer->incoming_capacity) return 0;
    capacity = peer->incoming_capacity ? peer->incoming_capacity : 256u;
    if (capacity > peer->incoming_limit) capacity = peer->incoming_limit;
    while (capacity < wanted) {
        if (capacity > peer->incoming_limit / 2u) {
            capacity = peer->incoming_limit;
            break;
        }
        capacity *= 2u;
    }
    if (capacity < wanted) capacity = wanted;
    storage = (unsigned char *)malloc(capacity);
    if (!storage) return -1;
    if (peer->incoming_length) {
        first = peer->incoming_capacity - peer->incoming_head;
        if (first > peer->incoming_length) first = peer->incoming_length;
        if (first) memcpy(storage, peer->incoming + peer->incoming_head, first);
        if (peer->incoming_length > first)
            memcpy(storage + first, peer->incoming,
                   peer->incoming_length - first);
    }
    free(peer->incoming);
    peer->incoming = storage;
    peer->incoming_capacity = capacity;
    peer->incoming_head = 0;
    return 0;
}

int flat_virtual_net_tcp_send(FlatVirtualNet *network, uint64_t peer_id,
                              const void *data, size_t length) {
    FlatVirtualTcpPeer *peer, *destination;
    size_t tail, first;
    if (!network || !peer_id || (length && !data)) return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    if (peer->write_closed) return FLAT_VIRTUAL_NET_CLOSED;
    destination = peer->peer;
    if (!destination || destination->closed || destination->peer_closed)
        return FLAT_VIRTUAL_NET_CLOSED;
    if (length > destination->incoming_limit - destination->incoming_length ||
        length > network->config.max_tcp_queued_bytes_total - network->tcp_queued_bytes) {
        if (network->tcp_backpressure_events != UINT64_MAX)
            network->tcp_backpressure_events++;
        return FLAT_VIRTUAL_NET_BACKPRESSURE;
    }
    if (!length) return FLAT_VIRTUAL_NET_OK;
    if (tcp_peer_reserve(destination, destination->incoming_length + length) != 0)
        return FLAT_VIRTUAL_NET_CAPACITY;
    tail = (destination->incoming_head + destination->incoming_length) %
           destination->incoming_capacity;
    first = destination->incoming_capacity - tail;
    if (first > length) first = length;
    memcpy(destination->incoming + tail, data, first);
    if (length > first)
        memcpy(destination->incoming, (const unsigned char *)data + first,
               length - first);
    destination->incoming_length += length;
    network->tcp_queued_bytes += length;
    tcp_peer_notify(destination);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_peek(FlatVirtualNet *network, uint64_t peer_id,
                              void *buffer, size_t capacity,
                              size_t *out_length) {
    FlatVirtualTcpPeer *peer;
    size_t first;
    if (out_length) *out_length = 0;
    if (!network || !peer_id || !buffer || !capacity || !out_length)
        return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    if (!peer->incoming_length) {
        if (peer->peer_closed) return FLAT_VIRTUAL_NET_CLOSED;
        if (peer->peer_eof) return FLAT_VIRTUAL_NET_EOF;
        return FLAT_VIRTUAL_NET_EMPTY;
    }
    *out_length = peer->incoming_length < capacity ? peer->incoming_length : capacity;
    first = peer->incoming_capacity - peer->incoming_head;
    if (first > *out_length) first = *out_length;
    memcpy(buffer, peer->incoming + peer->incoming_head, first);
    if (*out_length > first)
        memcpy((unsigned char *)buffer + first, peer->incoming,
               *out_length - first);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_consume(FlatVirtualNet *network, uint64_t peer_id,
                                 size_t length) {
    FlatVirtualTcpPeer *peer;
    if (!network || !peer_id) return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    if (length > peer->incoming_length) return FLAT_VIRTUAL_NET_INVALID;
    if (peer->incoming_capacity)
        peer->incoming_head = (peer->incoming_head + length) % peer->incoming_capacity;
    peer->incoming_length -= length;
    if (network->tcp_queued_bytes >= length)
        network->tcp_queued_bytes -= length;
    else
        network->tcp_queued_bytes = 0;
    if (!peer->incoming_length) {
        free(peer->incoming);
        peer->incoming = NULL;
        peer->incoming_capacity = 0;
        peer->incoming_head = 0;
    }
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_shutdown_write(FlatVirtualNet *network, uint64_t peer_id) {
    FlatVirtualTcpPeer *peer, *destination;
    if (!network || !peer_id) return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    if (peer->write_closed) return FLAT_VIRTUAL_NET_CLOSED;
    peer->write_closed = 1;
    destination = peer->peer;
    if (destination && !destination->closed) {
        destination->peer_eof = 1;
        tcp_peer_notify(destination);
    }
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_close(FlatVirtualNet *network, uint64_t peer_id) {
    FlatVirtualTcpPeer *peer, *remote;
    if (!network || !peer_id) return FLAT_VIRTUAL_NET_INVALID;
    peer = tcp_find_peer(network, peer_id);
    if (!peer || peer->closed) return FLAT_VIRTUAL_NET_NOT_FOUND;
    remote = peer->peer;
    peer->peer = NULL;
    peer->closed = 1;
    if (remote && !remote->closed) {
        remote->peer = NULL;
        remote->peer_closed = 1;
        if (network->tcp_queued_bytes >= remote->incoming_length)
            network->tcp_queued_bytes -= remote->incoming_length;
        else
            network->tcp_queued_bytes = 0;
        remote->incoming_length = 0;
        remote->incoming_head = 0;
        free(remote->incoming);
        remote->incoming = NULL;
        remote->incoming_capacity = 0;
        tcp_peer_notify(remote);
    }
    tcp_peer_unlink_free(network, peer);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_stop(FlatVirtualNet *network, uint64_t listener_id) {
    FlatVirtualTcpListener *listener;
    FlatVirtualTcpPeer *peer;
    if (!network || !listener_id) return FLAT_VIRTUAL_NET_INVALID;
    listener = tcp_find_listener(network, listener_id);
    if (!listener || !listener->active) return FLAT_VIRTUAL_NET_NOT_FOUND;
    listener->active = 0;
    listener->notify = NULL;
    listener->notify_user = NULL;
    peer = listener->pending_head;
    listener->pending_head = listener->pending_tail = NULL;
    listener->pending_count = 0;
    while (peer) {
        FlatVirtualTcpPeer *next = peer->accept_next;
        FlatVirtualTcpPeer *client = peer->peer;
        peer->accept_next = NULL;
        if (client && !client->closed) {
            client->peer = NULL;
            client->peer_closed = 1;
            tcp_peer_notify(client);
        }
        peer->peer = NULL;
        tcp_peer_unlink_free(network, peer);
        peer = next;
    }
    tcp_listener_unlink_free(network, listener);
    return FLAT_VIRTUAL_NET_OK;
}

int flat_virtual_net_tcp_listener_state(const FlatVirtualNet *network,
                                        uint64_t listener_id) {
    FlatVirtualTcpListener *listener = tcp_find_listener((FlatVirtualNet *)network,
                                                          listener_id);
    if (listener) return listener->active ? 1 : 2;
    return tcp_was_recently_stopped(network, listener_id) ? 2 : 0;
}

int flat_virtual_net_tcp_peer_state(const FlatVirtualNet *network,
                                    uint64_t peer_id) {
    FlatVirtualTcpPeer *peer = tcp_find_peer((FlatVirtualNet *)network, peer_id);
    if (!peer || peer->closed) return 0;
    if (peer->peer_closed) return 4;
    if (peer->peer_eof) return 2;
    if (peer->write_closed) return 3;
    return 1;
}

int flat_virtual_net_tcp_pending_accepts(const FlatVirtualNet *network,
                                         uint64_t listener_id,
                                         size_t *out_pending) {
    FlatVirtualTcpListener *listener;
    if (out_pending) *out_pending = 0;
    if (!network || !listener_id || !out_pending) return FLAT_VIRTUAL_NET_INVALID;
    listener = tcp_find_listener((FlatVirtualNet *)network, listener_id);
    if (!listener) {
        if (tcp_was_recently_stopped(network, listener_id)) return FLAT_VIRTUAL_NET_OK;
        return FLAT_VIRTUAL_NET_NOT_FOUND;
    }
    *out_pending = listener->pending_count;
    return FLAT_VIRTUAL_NET_OK;
}
