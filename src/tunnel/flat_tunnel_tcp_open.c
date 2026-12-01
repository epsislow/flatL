#include "flat_tunnel_tcp_open.h"
#include "flat_time.h"

#include <stdlib.h>
#include <string.h>

#define TCP_OPEN_MAX_TIMEOUT 300000u

typedef struct TcpOpenSlot {
    uint64_t peer_id;
    uint32_t channel_id;
    uint64_t request_id;
    double deadline_ms;
    FlatTunnelConnector *connector;
    int used;
    int opened;
} TcpOpenSlot;

struct FlatTunnelTcpOpenManager {
    const FlatTunnelDestinationPolicy *policy;
    FlatTunnelResolver *resolver;
    FlatTunnelTcpOpenCallbacks callbacks;
    void *callback_context;
    TcpOpenSlot *slots;
    size_t capacity;
    size_t pending;
    size_t used_count;
    uint32_t timeout_ms;
};

static TcpOpenSlot *find_slot(FlatTunnelTcpOpenManager *m, uint64_t peer,
                              uint32_t channel) {
    size_t i;
    if (!m) return NULL;
    for (i = 0; i < m->capacity; ++i)
        if (m->slots[i].used && m->slots[i].peer_id == peer &&
            m->slots[i].channel_id == channel) return &m->slots[i];
    return NULL;
}

static TcpOpenSlot *find_request(FlatTunnelTcpOpenManager *m, uint64_t request) {
    size_t i;
    if (!m || !request) return NULL;
    for (i = 0; i < m->capacity; ++i)
        if (m->slots[i].used && m->slots[i].request_id == request) return &m->slots[i];
    return NULL;
}

static TcpOpenSlot *free_slot(FlatTunnelTcpOpenManager *m) {
    size_t i;
    for (i = 0; i < m->capacity; ++i) if (!m->slots[i].used) return &m->slots[i];
    return NULL;
}

static void slot_clear(FlatTunnelTcpOpenManager *m, TcpOpenSlot *s) {
    int was_opened;
    if (!m || !s || !s->used) return;
    was_opened = s->opened;
    if (s->request_id) (void)flat_tunnel_resolver_cancel(m->resolver, s->request_id);
    if (s->connector) flat_tunnel_connector_destroy(s->connector);
    if (was_opened && m->callbacks.on_channel_close)
        m->callbacks.on_channel_close(m->callback_context, s->peer_id, s->channel_id);
    memset(s, 0, sizeof *s);
    if (!was_opened && m->pending) m->pending--;
    if (m->used_count) m->used_count--;
}

static void notify_result(FlatTunnelTcpOpenManager *m, TcpOpenSlot *s,
                          FlatTunnelTcpOpenStatus status, const char *error,
                          FlatTcpDescriptor socket, const FlatTcpAddress *remote) {
    uint64_t peer = s->peer_id;
    uint32_t channel = s->channel_id;
    if (s->request_id) (void)flat_tunnel_resolver_cancel(m->resolver, s->request_id);
    if (s->connector) {
        flat_tunnel_connector_destroy(s->connector);
        s->connector = NULL;
    }
    s->request_id = 0;
    if (status == FLAT_TUNNEL_TCP_OPEN_OK) {
        s->opened = 1;
        if (m->pending) m->pending--;
    } else {
        memset(s, 0, sizeof *s);
        if (m->pending) m->pending--;
        if (m->used_count) m->used_count--;
    }
    if (m->callbacks.on_result)
        m->callbacks.on_result(m->callback_context, peer, channel, status,
                               error, socket, remote);
    else if (socket != FLAT_TCP_INVALID_DESCRIPTOR)
        (void)flat_tcp_socket_close(socket);
}

static void resolver_complete(void *context, const FlatTunnelResolveResult *result) {
    FlatTunnelTcpOpenManager *m = (FlatTunnelTcpOpenManager *)context;
    TcpOpenSlot *s = find_request(m, result->request_id);
    double remaining;
    uint32_t timeout;
    if (!s) return; /* channel was closed while getaddrinfo was in flight */
    s->request_id = 0;
    if (result->status != FLAT_TUNNEL_RESOLVE_OK) {
        notify_result(m, s,
            result->status == FLAT_TUNNEL_RESOLVE_TIMEOUT ? FLAT_TUNNEL_TCP_OPEN_TIMEOUT :
            result->status == FLAT_TUNNEL_RESOLVE_CANCELLED ? FLAT_TUNNEL_TCP_OPEN_CANCELLED :
            FLAT_TUNNEL_TCP_OPEN_FAILED,
            result->status == FLAT_TUNNEL_RESOLVE_POLICY_DENIED ? "destination address denied" :
            result->status == FLAT_TUNNEL_RESOLVE_NOT_FOUND ? "destination host not found" :
            result->status == FLAT_TUNNEL_RESOLVE_TIMEOUT ? "TCP_OPEN resolution timed out" :
            "TCP_OPEN resolution failed", FLAT_TCP_INVALID_DESCRIPTOR, NULL);
        return;
    }
    remaining = s->deadline_ms - flat_time_monotonic_ms();
    if (remaining <= 0.0) {
        notify_result(m, s, FLAT_TUNNEL_TCP_OPEN_TIMEOUT,
                      "TCP_OPEN deadline expired during DNS resolution",
                      FLAT_TCP_INVALID_DESCRIPTOR, NULL);
        return;
    }
    timeout = remaining > (double)TCP_OPEN_MAX_TIMEOUT ? TCP_OPEN_MAX_TIMEOUT : (uint32_t)remaining;
    s->connector = flat_tunnel_connector_create(m->policy);
    if (!s->connector || flat_tunnel_connector_start(s->connector, result, timeout) != 0) {
        notify_result(m, s, FLAT_TUNNEL_TCP_OPEN_FAILED,
                      "unable to start pinned TCP connection",
                      FLAT_TCP_INVALID_DESCRIPTOR, NULL);
        return;
    }
    if (flat_tunnel_connector_status(s->connector) == FLAT_TUNNEL_CONNECT_FAILED)
        notify_result(m, s, FLAT_TUNNEL_TCP_OPEN_FAILED, "all destination addresses refused connection",
                      FLAT_TCP_INVALID_DESCRIPTOR, NULL);
}

FlatTunnelTcpOpenManager *flat_tunnel_tcp_open_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelTcpOpenConfig *config,
    const FlatTunnelTcpOpenCallbacks *callbacks, void *callback_context) {
    FlatTunnelTcpOpenManager *m;
    FlatTunnelResolverConfig resolver_config;
    if (!policy || !config || !callbacks || !callbacks->on_result ||
        config->resolver_workers < 1 || config->resolver_workers > 4 ||
        config->max_pending < 1 || config->max_pending > 1024 ||
        config->max_channels < config->max_pending || config->max_channels > 4096 ||
        config->timeout_ms < 1 || config->timeout_ms > TCP_OPEN_MAX_TIMEOUT) return NULL;
    m = (FlatTunnelTcpOpenManager *)calloc(1, sizeof *m);
    if (!m) return NULL;
    m->slots = (TcpOpenSlot *)calloc(config->max_channels, sizeof *m->slots);
    if (!m->slots) { free(m); return NULL; }
    memset(&resolver_config, 0, sizeof resolver_config);
    resolver_config.worker_count = config->resolver_workers;
    resolver_config.max_pending = config->max_pending;
    resolver_config.max_addresses = 16;
    resolver_config.policy = policy;
    m->resolver = flat_tunnel_resolver_create(&resolver_config, NULL, 0);
    if (!m->resolver) { free(m->slots); free(m); return NULL; }
    m->policy = policy;
    m->callbacks = *callbacks;
    m->callback_context = callback_context;
    m->capacity = config->max_channels;
    m->timeout_ms = config->timeout_ms;
    return m;
}

int flat_tunnel_tcp_open_submit(FlatTunnelTcpOpenManager *m, uint64_t peer_id,
                                const FlatTunnelMessage *message) {
    TcpOpenSlot *s;
    uint64_t request_id = 0;
    char host[FLAT_TUNNEL_HOST_MAX + 1u];
    int rc;
    if (!m || !peer_id || !message || message->type != FLAT_TUNNEL_TCP_OPEN ||
        !message->channel_id || !message->host || !message->host_length ||
        message->host_length > FLAT_TUNNEL_HOST_MAX || !message->port)
        return -1;
    if (find_slot(m, peer_id, message->channel_id)) return 1;
    if (m->used_count >= m->capacity) return 2;
    if (!flat_tunnel_destination_policy_check_host(m->policy, message->host,
            message->host_length, message->port)) return -1;
    s = free_slot(m);
    if (!s) return 2;
    memset(s, 0, sizeof *s);
    s->used = 1;
    s->peer_id = peer_id;
    s->channel_id = message->channel_id;
    s->deadline_ms = flat_time_monotonic_ms() + (double)m->timeout_ms;
    m->pending++;
    m->used_count++;
    /* FLT1 carries a length-delimited hostname, not a NUL-terminated C
     * string. Copy it into bounded local storage before calling getaddrinfo. */
    memcpy(host, message->host, message->host_length);
    host[message->host_length] = '\0';
    rc = flat_tunnel_resolver_submit(m->resolver, host, message->port,
                                     m->timeout_ms, &request_id);
    if (rc != 0) {
        memset(s, 0, sizeof *s);
        m->pending--;
        m->used_count--;
        return rc == 1 ? 2 : -1;
    }
    s->request_id = request_id;
    return 0;
}

size_t flat_tunnel_tcp_open_poll(FlatTunnelTcpOpenManager *m, uint32_t wait_ms) {
    size_t work = 0, i;
    (void)wait_ms; /* resolver workers are polled without blocking the relay owner loop */
    if (!m) return 0;
    work += flat_tunnel_resolver_poll(m->resolver, m->capacity, resolver_complete, m);
    for (i = 0; i < m->capacity; ++i) {
        TcpOpenSlot *s = &m->slots[i];
        FlatTunnelConnectStatus status;
        FlatTcpDescriptor socket = FLAT_TCP_INVALID_DESCRIPTOR;
        FlatTcpAddress remote;
        if (!s->used || !s->connector) continue;
        status = flat_tunnel_connector_poll(s->connector, 0);
        if (status == FLAT_TUNNEL_CONNECTED) {
            if (flat_tunnel_connector_take_socket(s->connector, &socket, &remote) == 0)
                notify_result(m, s, FLAT_TUNNEL_TCP_OPEN_OK, NULL, socket, &remote);
            else notify_result(m, s, FLAT_TUNNEL_TCP_OPEN_FAILED, "connected socket transfer failed",
                               FLAT_TCP_INVALID_DESCRIPTOR, NULL);
            work++;
        } else if (status == FLAT_TUNNEL_CONNECT_TIMEOUT || status == FLAT_TUNNEL_CONNECT_FAILED) {
            notify_result(m, s, status == FLAT_TUNNEL_CONNECT_TIMEOUT ? FLAT_TUNNEL_TCP_OPEN_TIMEOUT :
                          FLAT_TUNNEL_TCP_OPEN_FAILED,
                          status == FLAT_TUNNEL_CONNECT_TIMEOUT ? "TCP_OPEN connection timed out" :
                          "all destination addresses failed", FLAT_TCP_INVALID_DESCRIPTOR, NULL);
            work++;
        }
    }
    return work;
}

void flat_tunnel_tcp_open_close_channel(FlatTunnelTcpOpenManager *m,
                                        uint64_t peer_id, uint32_t channel_id) {
    TcpOpenSlot *s = find_slot(m, peer_id, channel_id);
    if (s) slot_clear(m, s);
}

void flat_tunnel_tcp_open_peer_closed(FlatTunnelTcpOpenManager *m, uint64_t peer_id) {
    size_t i;
    if (!m || !peer_id) return;
    for (i = 0; i < m->capacity; ++i)
        if (m->slots[i].used && m->slots[i].peer_id == peer_id) slot_clear(m, &m->slots[i]);
}

size_t flat_tunnel_tcp_open_pending(const FlatTunnelTcpOpenManager *m) {
    return m ? m->pending : 0;
}

size_t flat_tunnel_tcp_open_channels(const FlatTunnelTcpOpenManager *m) {
    return m ? m->used_count : 0;
}

void flat_tunnel_tcp_open_destroy(FlatTunnelTcpOpenManager *m) {
    size_t i;
    if (!m) return;
    for (i = 0; i < m->capacity; ++i) if (m->slots[i].used) slot_clear(m, &m->slots[i]);
    flat_tunnel_resolver_destroy(m->resolver);
    free(m->slots);
    free(m);
}
