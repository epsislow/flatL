#include "flat_tunnel_udp_bridge.h"
#include "flat_tunnel_resolver.h"
#include <stdlib.h>
#include <string.h>

#define UDP_HOST_TEXT_MAX (FLAT_TUNNEL_HOST_MAX + 1u)

typedef struct UdpSlot {
    uint64_t peer;
    uint32_t channel;
    FlatUdpDescriptor socket;
    int family;
    unsigned char *pending;
    size_t pending_length;
    FlatTcpAddress pending_remote;
    uint64_t dns_request_id;
    unsigned char *dns_pending_data;
    size_t dns_pending_length;
    char dns_pending_host[FLAT_TUNNEL_HOST_MAX + 1u];
    uint16_t dns_pending_port;
    FlatTcpAddress dns_resolved_address;
    int dns_resolved;
    char pinned_host[FLAT_TUNNEL_HOST_MAX + 1u];
    uint16_t pinned_port;
    FlatTcpAddress pinned_address;
    int pin_valid;
    int used;
} UdpSlot;

struct FlatTunnelUdpBridge {
    const FlatTunnelDestinationPolicy *policy;
    FlatTunnelUdpBridgeConfig config;
    FlatTunnelUdpBridgeCallbacks callbacks;
    FlatTunnelResolver *resolver;
    uint32_t dns_timeout_ms;
    void *context;
    UdpSlot *slots;
    size_t count;
    size_t dns_lookups;
    int platform_initialized;
};

static int numeric_address(const unsigned char *host, uint16_t length,
                           uint16_t port, FlatTcpAddress *out) {
    char text[UDP_HOST_TEXT_MAX];
    if (!host || !length || length > FLAT_TUNNEL_HOST_MAX || !out) return -1;
    memcpy(text, host, length); text[length] = '\0';
    if (text[0] == '[' && length >= 3 && text[length - 1] == ']') {
        memmove(text, text + 1, length - 2u); text[length - 2u] = '\0';
    }
    return flat_tcp_address_parse(text, port, out);
}

static int slot_find(const FlatTunnelUdpBridge *b, uint64_t peer, uint32_t channel) {
    size_t i;
    for (i = 0; i < b->config.max_sockets; ++i)
        if (b->slots[i].used && b->slots[i].peer == peer &&
            b->slots[i].channel == channel) return (int)i;
    return -1;
}

static void slot_release(FlatTunnelUdpBridge *b, UdpSlot *s, const char *event) {
    uint64_t peer = s->peer; uint32_t channel = s->channel;
    if (s->dns_request_id && b->resolver)
        (void)flat_tunnel_resolver_cancel(b->resolver, s->dns_request_id);
    if (s->socket != FLAT_UDP_INVALID_DESCRIPTOR) (void)flat_udp_socket_close(s->socket);
    free(s->pending);
    free(s->dns_pending_data);
    memset(s, 0, sizeof *s);
    s->socket = FLAT_UDP_INVALID_DESCRIPTOR;
    if (b->count) --b->count;
    if (event && b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, channel, event, NULL);
}

static int send_bound(FlatTunnelUdpBridge *b, uint64_t peer, uint32_t channel,
                      int status, uint16_t port, const char *error) {
    FlatTunnelMessage m;
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_UDP_BOUND; m.channel_id = channel;
    m.status = status ? 1u : 0u; m.port = status ? 0u : port;
    if (error) { m.error = (const unsigned char *)error; m.error_length = (uint16_t)strlen(error); }
    return b->callbacks.send_message(b->context, peer, &m);
}

FlatTunnelUdpBridge *flat_tunnel_udp_bridge_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelUdpBridgeConfig *config,
    const FlatTunnelUdpBridgeCallbacks *callbacks, void *context) {
    FlatTunnelUdpBridge *b;
    if (!policy || !config || !callbacks || !callbacks->send_message ||
        !config->max_sockets || config->max_sockets > 4096u ||
        !config->max_sockets_per_peer || config->max_sockets_per_peer > 256u ||
        config->max_sockets_per_peer > config->max_sockets ||
        !config->max_datagrams_per_poll || config->max_datagrams_per_poll > 256u ||
        !config->max_datagram_bytes || config->max_datagram_bytes > FLAT_TUNNEL_UDP_DATAGRAM_MAX ||
        config->dns_workers > 4u ||
        (config->dns_workers && (!config->dns_max_pending || config->dns_max_pending > 1024u)) ||
        (!config->dns_workers && (config->dns_max_pending || config->dns_timeout_ms)) ||
        config->dns_timeout_ms > 300000u)
        return NULL;
    if (flat_udp_platform_init() != 0) return NULL;
    b = (FlatTunnelUdpBridge *)calloc(1, sizeof *b);
    if (!b) { (void)flat_udp_platform_cleanup(); return NULL; }
    b->platform_initialized = 1;
    b->slots = (UdpSlot *)calloc(config->max_sockets, sizeof *b->slots);
    if (!b->slots) { (void)flat_udp_platform_cleanup(); free(b); return NULL; }
    b->policy = policy; b->config = *config; b->callbacks = *callbacks; b->context = context;
    if (config->dns_workers) {
        FlatTunnelResolverConfig resolver_config;
        memset(&resolver_config, 0, sizeof resolver_config);
        resolver_config.worker_count = config->dns_workers;
        resolver_config.max_pending = config->dns_max_pending;
        resolver_config.max_addresses = 16;
        resolver_config.socket_type = FLAT_TUNNEL_RESOLVER_DATAGRAM;
        resolver_config.policy = policy;
        b->resolver = flat_tunnel_resolver_create(&resolver_config, NULL, 0);
        if (!b->resolver) {
            free(b->slots);
            (void)flat_udp_platform_cleanup();
            free(b);
            return NULL;
        }
        b->dns_timeout_ms = config->dns_timeout_ms ? config->dns_timeout_ms : 5000u;
    }
    return b;
}

static int host_equal(const char *a, const char *b) {
    size_t na, nb, i;
    if (!a || !b) return 0;
    na = strlen(a); nb = strlen(b);
    if (na && a[na - 1] == '.') --na;
    if (nb && b[nb - 1] == '.') --nb;
    if (na != nb) return 0;
    for (i = 0; i < na; ++i) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return 0;
    }
    return 1;
}

static int udp_send(FlatTunnelUdpBridge *b, UdpSlot *s,
                    const FlatTcpAddress *destination,
                    const unsigned char *data, size_t length) {
    static const unsigned char empty_datagram = 0;
    const void *payload = data ? (const void *)data : (const void *)&empty_datagram;
    long sent = flat_udp_socket_send_to(s->socket, destination, payload, length);
    (void)b;
    if (sent == FLAT_UDP_IO_WOULD_BLOCK) return -2;
    return sent >= 0 && (size_t)sent == length ? 0 : -1;
}

static void dns_pending_clear(UdpSlot *s) {
    free(s->dns_pending_data);
    s->dns_pending_data = NULL;
    s->dns_pending_length = 0;
    s->dns_pending_host[0] = '\0';
    s->dns_pending_port = 0;
    s->dns_request_id = 0;
    s->dns_resolved = 0;
    memset(&s->dns_resolved_address, 0, sizeof s->dns_resolved_address);
}

static int dns_pending_send(FlatTunnelUdpBridge *b, UdpSlot *s) {
    int rc;
    if (!s->dns_pending_data || !s->dns_resolved) return 0;
    rc = udp_send(b, s, &s->dns_resolved_address,
                  s->dns_pending_data, s->dns_pending_length);
    if (rc != 0) return rc;
    memcpy(s->pinned_host, s->dns_pending_host, strlen(s->dns_pending_host) + 1u);
    s->pinned_port = s->dns_pending_port;
    s->pinned_address = s->dns_resolved_address;
    s->pin_valid = 1;
    dns_pending_clear(s);
    return 0;
}

static UdpSlot *slot_find_request(FlatTunnelUdpBridge *b, uint64_t request_id) {
    size_t i;
    if (!b || !request_id) return NULL;
    for (i = 0; i < b->config.max_sockets; ++i)
        if (b->slots[i].used && b->slots[i].dns_request_id == request_id)
            return &b->slots[i];
    return NULL;
}

static void resolver_complete(void *context, const FlatTunnelResolveResult *result) {
    FlatTunnelUdpBridge *b = (FlatTunnelUdpBridge *)context;
    UdpSlot *s = slot_find_request(b, result->request_id);
    int rc;
    if (!s) return; /* channel closed while DNS was running */
    s->dns_request_id = 0;
    if (result->status != FLAT_TUNNEL_RESOLVE_OK || !result->address_count) {
        slot_release(b, s, "dns-error");
        return;
    }
    /* Resolver checks every returned address against policy. Pin one exact
     * numeric result; never resolve the hostname again for this channel pin. */
    {
        size_t i, selected = 0;
        for (i = 0; i < result->address_count; ++i) {
            if (result->addresses[i].family == s->family) { selected = i; break; }
        }
        s->dns_resolved_address = result->addresses[selected];
    }
    s->dns_resolved = 1;
    rc = dns_pending_send(b, s);
    if (rc == -1) slot_release(b, s, "send-error");
}

int flat_tunnel_udp_bridge_message(FlatTunnelUdpBridge *b, uint64_t peer,
                                   const FlatTunnelMessage *m) {
    int index;
    if (!b || !peer || !m) return -1;
    index = slot_find(b, peer, m->channel_id);
    if (m->type == FLAT_TUNNEL_UDP_BIND) {
        FlatTcpAddress bind_address, actual;
        FlatUdpDescriptor socket = FLAT_UDP_INVALID_DESCRIPTOR;
        size_t i, peer_count = 0;
        char host[UDP_HOST_TEXT_MAX];
        if (index >= 0) return -1;
        for (i = 0; i < b->config.max_sockets; ++i) {
            if (b->slots[i].used && b->slots[i].peer == peer) ++peer_count;
        }
        if (peer_count >= b->config.max_sockets_per_peer ||
            b->count >= b->config.max_sockets) {
            (void)send_bound(b, peer, m->channel_id, 1, 0, "UDP socket capacity exhausted");
            return 0;
        }
        if (m->host_length == 0) strcpy(host, "0.0.0.0");
        else {
            size_t host_length = m->host_length;
            memcpy(host, m->host, host_length); host[host_length] = '\0';
            if (host[0] == '[' && host_length >= 3 && host[host_length - 1] == ']') {
                memmove(host, host + 1, host_length - 2u); host[host_length - 2u] = '\0';
            }
        }
        if (flat_tcp_address_parse(host, m->port, &bind_address) != 0 ||
            flat_udp_socket_bind(&bind_address, &socket, &actual) != 0) {
            (void)send_bound(b, peer, m->channel_id, 1, 0, "UDP bind failed or address is not numeric");
            return 0;
        }
        for (i = 0; i < b->config.max_sockets && b->slots[i].used; ++i) {}
        if (i == b->config.max_sockets) { (void)flat_udp_socket_close(socket); return -1; }
        b->slots[i].used = 1; b->slots[i].peer = peer; b->slots[i].channel = m->channel_id;
        b->slots[i].socket = socket; b->slots[i].family = bind_address.family; ++b->count;
        if (send_bound(b, peer, m->channel_id, 0, actual.port, NULL) != 0) {
            slot_release(b, &b->slots[i], NULL); return -1;
        }
        if (b->callbacks.on_channel_event)
            b->callbacks.on_channel_event(b->context, peer, m->channel_id, "bound", NULL);
        return 0;
    }
    if (m->type == FLAT_TUNNEL_UDP_DATAGRAM) {
        FlatTcpAddress destination;
        char host[UDP_HOST_TEXT_MAX];
        int numeric;
        UdpSlot *slot;
        if (index < 0 || m->data_length > b->config.max_datagram_bytes ||
            (m->data_length && !m->data) || !m->host || !m->host_length ||
            m->host_length > FLAT_TUNNEL_HOST_MAX || !m->port)
            return -1;
        slot = &b->slots[index];
        /* A pending DNS lookup/send owns the channel's next datagram. The
         * gateway retries later messages in order instead of overtaking it. */
        if (slot->dns_pending_data) return -2;
        memcpy(host, m->host, m->host_length); host[m->host_length] = '\0';
        numeric = numeric_address(m->host, m->host_length, m->port, &destination) == 0;
        if (numeric) {
            if (flat_tunnel_destination_policy_check_host(b->policy, m->host,
                    m->host_length, m->port) != 1 ||
                flat_tunnel_destination_policy_check_address(b->policy, &destination) != 1)
                return -1;
            return udp_send(b, slot, &destination, m->data, m->data_length);
        }
        if (!flat_tunnel_destination_policy_check_host(b->policy, m->host,
                m->host_length, m->port)) return -1;
        if (slot->pin_valid && slot->pinned_port == m->port &&
            host_equal(slot->pinned_host, host))
            return udp_send(b, slot, &slot->pinned_address, m->data, m->data_length);
        if (!b->resolver) return -1;
        slot->dns_pending_data = (unsigned char *)malloc(m->data_length ? m->data_length : 1u);
        if (!slot->dns_pending_data) return -1;
        if (m->data_length) memcpy(slot->dns_pending_data, m->data, m->data_length);
        slot->dns_pending_length = m->data_length;
        memcpy(slot->dns_pending_host, host, m->host_length + 1u);
        slot->dns_pending_port = m->port;
        {
            uint64_t request_id = 0;
            int rc = flat_tunnel_resolver_submit(b->resolver, host, m->port,
                                                  b->dns_timeout_ms, &request_id);
            if (rc != 0) {
                dns_pending_clear(slot);
                return rc == 1 ? -2 : -1;
            }
            slot->dns_request_id = request_id;
            ++b->dns_lookups;
        }
        return 0;
    }
    if (m->type == FLAT_TUNNEL_UDP_CLOSE) {
        if (index < 0) return 0;
        slot_release(b, &b->slots[index], "closed");
        return 0;
    }
    return 1;
}

static int flush_pending(FlatTunnelUdpBridge *b, UdpSlot *s) {
    FlatTunnelMessage m;
    char host[64];
    int rc;
    if (!s->pending) return 0;
    if (flat_tcp_address_format(&s->pending_remote, host, sizeof host) != 0) return -1;
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_UDP_DATAGRAM; m.channel_id = s->channel;
    m.host = (const unsigned char *)host; m.host_length = (uint16_t)strlen(host);
    m.port = s->pending_remote.port; m.data = s->pending;
    m.data_length = (uint32_t)s->pending_length;
    rc = b->callbacks.send_message(b->context, s->peer, &m);
    if (rc == -2) return 1;
    if (rc != 0) return -1;
    free(s->pending); s->pending = NULL; s->pending_length = 0;
    return 0;
}

size_t flat_tunnel_udp_bridge_poll(FlatTunnelUdpBridge *b) {
    size_t i, work = 0;
    if (!b) return 0;
    if (b->resolver) work += flat_tunnel_resolver_poll(b->resolver,
        b->config.dns_max_pending, resolver_complete, b);
    for (i = 0; i < b->config.max_sockets; ++i) {
        UdpSlot *s = &b->slots[i];
        size_t count = 0;
        if (!s->used) continue;
        if (s->dns_pending_data && s->dns_resolved) {
            int dns_rc = dns_pending_send(b, s);
            ++work;
            if (dns_rc == -1) { slot_release(b, s, "send-error"); continue; }
            if (dns_rc == -2) continue;
        }
        if (s->pending) {
            int rc = flush_pending(b, s);
            ++work;
            if (rc < 0) { slot_release(b, s, "error"); continue; }
            if (rc > 0) continue;
            ++count;
        }
        for (; count < b->config.max_datagrams_per_poll; ++count) {
            unsigned char *buffer = (unsigned char *)malloc(b->config.max_datagram_bytes);
            FlatTcpAddress remote;
            long received;
            FlatTunnelMessage m;
            char host[64];
            int rc;
            if (!buffer) break;
            received = flat_udp_socket_receive_from(s->socket, buffer,
                b->config.max_datagram_bytes, &remote);
            if (received == FLAT_UDP_IO_WOULD_BLOCK) { free(buffer); break; }
            ++work;
            if (received == FLAT_UDP_IO_TRUNCATED) {
                free(buffer);
                if (b->callbacks.on_channel_event)
                    b->callbacks.on_channel_event(b->context, s->peer, s->channel,
                                                  "datagram-dropped", "datagram exceeds configured receive limit");
                continue;
            }
            if (received < 0) {
                free(buffer); slot_release(b, s, "error"); break;
            }
            if (flat_tcp_address_format(&remote, host, sizeof host) != 0) {
                free(buffer); slot_release(b, s, "error"); break;
            }
            memset(&m, 0, sizeof m);
            m.type = FLAT_TUNNEL_UDP_DATAGRAM; m.channel_id = s->channel;
            m.host = (const unsigned char *)host; m.host_length = (uint16_t)strlen(host);
            m.port = remote.port; m.data = buffer; m.data_length = (uint32_t)received;
            rc = b->callbacks.send_message(b->context, s->peer, &m);
            if (rc == -2) {
                s->pending = buffer; s->pending_length = (size_t)received;
                s->pending_remote = remote;
                break;
            }
            free(buffer);
            if (rc != 0) { slot_release(b, s, "error"); break; }
        }
    }
    return work;
}

void flat_tunnel_udp_bridge_peer_closed(FlatTunnelUdpBridge *b, uint64_t peer) {
    size_t i;
    if (!b || !peer) return;
    for (i = 0; i < b->config.max_sockets; ++i)
        if (b->slots[i].used && b->slots[i].peer == peer)
            slot_release(b, &b->slots[i], "peer-closed");
}
size_t flat_tunnel_udp_bridge_sockets(const FlatTunnelUdpBridge *b) { return b ? b->count : 0; }
size_t flat_tunnel_udp_bridge_dns_lookups(const FlatTunnelUdpBridge *b) { return b ? b->dns_lookups : 0; }
size_t flat_tunnel_udp_bridge_pending_bytes(const FlatTunnelUdpBridge *b) {
    size_t i, n = 0;
    if (!b) return 0;
    for (i = 0; i < b->config.max_sockets; ++i) if (b->slots[i].used)
        n += b->slots[i].pending_length + b->slots[i].dns_pending_length;
    return n;
}
void flat_tunnel_udp_bridge_destroy(FlatTunnelUdpBridge *b) {
    size_t i;
    if (!b) return;
    if (b->resolver) { flat_tunnel_resolver_destroy(b->resolver); b->resolver = NULL; }
    for (i = 0; i < b->config.max_sockets; ++i) if (b->slots[i].used) slot_release(b, &b->slots[i], NULL);
    free(b->slots);
    if (b->platform_initialized) (void)flat_udp_platform_cleanup();
    free(b);
}
