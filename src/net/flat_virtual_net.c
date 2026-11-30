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
    if (!selected.ephemeral_port_first) selected.ephemeral_port_first = 49152;
    if (!selected.ephemeral_port_last) selected.ephemeral_port_last = 65535;
    if (selected.ephemeral_port_first == 0 ||
        selected.ephemeral_port_first > selected.ephemeral_port_last ||
        selected.max_endpoints > 65536u ||
        selected.max_queued_datagrams_per_endpoint > 1048576u ||
        selected.max_queued_bytes_per_endpoint > 64u * 1024u * 1024u)
        return NULL;
    network = (FlatVirtualNet *)calloc(1, sizeof *network);
    if (!network) return NULL;
    network->endpoints = (FlatVirtualEndpoint *)calloc(selected.max_endpoints,
                                                        sizeof *network->endpoints);
    if (!network->endpoints) { free(network); return NULL; }
    network->config = selected;
    network->next_socket_id = 1;
    network->next_ephemeral_port = selected.ephemeral_port_first;
    return network;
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
        return FLAT_VIRTUAL_NET_BACKPRESSURE;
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
