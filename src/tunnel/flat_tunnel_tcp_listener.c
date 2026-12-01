#include "flat_tunnel_tcp_listener.h"
#include <stdlib.h>
#include <string.h>

#define LISTENER_CHANNEL_MIN 0x80000000u
#define LISTENER_CHANNEL_MAX 0xffffffffu

typedef struct ListenerSlot {
    uint64_t peer_id;
    uint32_t channel_id;
    FlatTcpDescriptor descriptor;
    uint16_t bound_port;
    int used;
} ListenerSlot;

typedef struct AcceptedSlot { uint64_t peer_id; uint32_t channel_id; int used; } AcceptedSlot;

typedef struct PeerIdSlot {
    uint64_t peer_id;
    uint32_t next_channel_id;
    int used;
} PeerIdSlot;

struct FlatTunnelTcpListenerManager {
    FlatTunnelTcpListenerConfig config;
    FlatTunnelTcpListenerCallbacks callbacks;
    void *context;
    ListenerSlot *listeners;
    PeerIdSlot *peers;
    AcceptedSlot *accepted;
    size_t listener_count;
    size_t accepted_count;
};

static ListenerSlot *find_listener(FlatTunnelTcpListenerManager *m, uint64_t peer, uint32_t channel) {
    size_t i;
    for (i = 0; i < m->config.max_listeners; ++i)
        if (m->listeners[i].used && m->listeners[i].peer_id == peer && m->listeners[i].channel_id == channel)
            return &m->listeners[i];
    return NULL;
}

static ListenerSlot *free_listener(FlatTunnelTcpListenerManager *m) {
    size_t i;
    for (i = 0; i < m->config.max_listeners; ++i) if (!m->listeners[i].used) return &m->listeners[i];
    return NULL;
}

static PeerIdSlot *peer_ids(FlatTunnelTcpListenerManager *m, uint64_t peer) {
    size_t i;
    PeerIdSlot *free_slot = NULL;
    for (i = 0; i < m->config.max_peers; ++i) {
        if (m->peers[i].used && m->peers[i].peer_id == peer) return &m->peers[i];
        if (!m->peers[i].used && !free_slot) free_slot = &m->peers[i];
    }
    if (!free_slot) return NULL;
    free_slot->used = 1; free_slot->peer_id = peer; free_slot->next_channel_id = LISTENER_CHANNEL_MIN;
    return free_slot;
}

static void clear_listener(FlatTunnelTcpListenerManager *m, ListenerSlot *s, int notify) {
    uint64_t peer; uint32_t channel;
    if (!s || !s->used) return;
    peer = s->peer_id; channel = s->channel_id;
    if (s->descriptor != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(s->descriptor);
    memset(s, 0, sizeof *s); s->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    if (m->listener_count) m->listener_count--;
    if (notify && m->callbacks.on_listener_stopped)
        m->callbacks.on_listener_stopped(m->context, peer, channel);
}

FlatTunnelTcpListenerManager *flat_tunnel_tcp_listener_create(
    const FlatTunnelTcpListenerConfig *config,
    const FlatTunnelTcpListenerCallbacks *callbacks, void *context) {
    FlatTunnelTcpListenerManager *m;
    if (!config || !callbacks || !callbacks->on_accepted || !callbacks->on_listen_result ||
        config->max_listeners < 1 || config->max_listeners > 1024 ||
        config->max_peers < 1 || config->max_peers > 4096 ||
        config->max_accepted_sockets < 1 || config->max_accepted_sockets > 4096 ||
        config->max_accepts_per_poll < 1 || config->max_accepts_per_poll > 64 ||
        config->default_backlog < 1 || config->default_backlog > 1024) return NULL;
    m = (FlatTunnelTcpListenerManager *)calloc(1, sizeof *m);
    if (!m) return NULL;
    m->listeners = (ListenerSlot *)calloc(config->max_listeners, sizeof *m->listeners);
    m->peers = (PeerIdSlot *)calloc(config->max_peers, sizeof *m->peers);
    m->accepted = (AcceptedSlot *)calloc(config->max_accepted_sockets, sizeof *m->accepted);
    if (!m->listeners || !m->peers || !m->accepted) { free(m->listeners); free(m->peers); free(m->accepted); free(m); return NULL; }
    m->config = *config; m->callbacks = *callbacks; m->context = context;
    return m;
}

int flat_tunnel_tcp_listener_message(FlatTunnelTcpListenerManager *m, uint64_t peer,
                                     const FlatTunnelMessage *message) {
    ListenerSlot *s;
    if (!m || !peer || !message) return -1;
    if (message->type == FLAT_TUNNEL_TCP_STOP_LISTENER) {
        s = find_listener(m, peer, message->channel_id);
        if (!s) return -1;
        clear_listener(m, s, 1);
        return 0;
    }
    if (message->type != FLAT_TUNNEL_TCP_LISTEN || !message->channel_id ||
        !message->host || message->host_length > FLAT_TUNNEL_HOST_MAX ||
        (message->host_length && memchr(message->host, '\0', message->host_length)) ||
        message->backlog > 1024 || find_listener(m, peer, message->channel_id)) return -1;
    s = free_listener(m);
    if (!s || m->listener_count >= m->config.max_listeners) {
        m->callbacks.on_listen_result(m->context, peer, message->channel_id, 1, 0, "TCP listener capacity exhausted");
        return 0;
    }
    {
        char host[FLAT_TUNNEL_HOST_MAX + 1u];
        FlatTcpAddress address, bound;
        FlatTcpDescriptor descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
        int backlog = message->backlog ? (int)message->backlog : m->config.default_backlog;
        if (message->host_length) { memcpy(host, message->host, message->host_length); host[message->host_length] = '\0'; }
        else host[0] = '\0';
        if (flat_tcp_address_parse(message->host_length ? host : NULL, message->port, &address) != 0 ||
            flat_tcp_socket_listen(&address, backlog, &descriptor, &bound) != 0) {
            m->callbacks.on_listen_result(m->context, peer, message->channel_id, 1, 0,
                                          "unable to bind TCP listener (numeric IPv4/IPv6 address required)");
            return 0;
        }
        memset(s, 0, sizeof *s); s->used = 1; s->peer_id = peer;
        s->channel_id = message->channel_id; s->descriptor = descriptor; s->bound_port = bound.port;
        m->listener_count++;
        m->callbacks.on_listen_result(m->context, peer, message->channel_id, 0, bound.port, NULL);
    }
    return 0;
}

size_t flat_tunnel_tcp_listener_poll(FlatTunnelTcpListenerManager *m) {
    size_t i, work = 0;
    if (!m) return 0;
    for (i = 0; i < m->config.max_listeners; ++i) {
        ListenerSlot *s = &m->listeners[i]; size_t accepted = 0;
        if (!s->used) continue;
        while (accepted < m->config.max_accepts_per_poll &&
               m->accepted_count < m->config.max_accepted_sockets) {
            FlatTcpDescriptor socket = FLAT_TCP_INVALID_DESCRIPTOR;
            FlatTcpAddress remote;
            int rc = flat_tcp_socket_accept(s->descriptor, &socket, &remote);
            if (rc == 1) break;
            if (rc < 0) { clear_listener(m, s, 1); work++; break; }
            {
                PeerIdSlot *ids = peer_ids(m, s->peer_id);
                uint32_t channel;
                if (!ids || ids->next_channel_id == 0 || ids->next_channel_id == LISTENER_CHANNEL_MAX) {
                    (void)flat_tcp_socket_close(socket); break;
                }
                channel = ids->next_channel_id++;
                {
                    size_t ai;
                    AcceptedSlot *reserved = NULL;
                    for (ai = 0; ai < m->config.max_accepted_sockets; ++ai)
                        if (!m->accepted[ai].used) { reserved = &m->accepted[ai]; break; }
                    if (!reserved) { (void)flat_tcp_socket_close(socket); break; }
                    reserved->used = 1; reserved->peer_id = s->peer_id;
                    reserved->channel_id = channel; m->accepted_count++;
                    if (m->callbacks.on_accepted(m->context, s->peer_id, s->channel_id,
                                                 channel, socket, &remote) != 0) {
                        if (reserved->used) {
                            memset(reserved, 0, sizeof *reserved);
                            if (m->accepted_count) m->accepted_count--;
                        }
                        (void)flat_tcp_socket_close(socket);
                    }
                }
            }
            accepted++; work++;
        }
    }
    return work;
}

void flat_tunnel_tcp_listener_peer_closed(FlatTunnelTcpListenerManager *m, uint64_t peer) {
    size_t i;
    if (!m || !peer) return;
    for (i = 0; i < m->config.max_listeners; ++i)
        if (m->listeners[i].used && m->listeners[i].peer_id == peer) clear_listener(m, &m->listeners[i], 0);
    for (i = 0; i < m->config.max_peers; ++i)
        if (m->peers[i].used && m->peers[i].peer_id == peer) memset(&m->peers[i], 0, sizeof m->peers[i]);
    for (i = 0; i < m->config.max_accepted_sockets; ++i)
        if (m->accepted[i].used && m->accepted[i].peer_id == peer) {
            memset(&m->accepted[i], 0, sizeof m->accepted[i]);
            if (m->accepted_count) m->accepted_count--;
        }
}
size_t flat_tunnel_tcp_listener_count(const FlatTunnelTcpListenerManager *m) { return m ? m->listener_count : 0; }
size_t flat_tunnel_tcp_listener_accepted_count(const FlatTunnelTcpListenerManager *m) { return m ? m->accepted_count : 0; }
void flat_tunnel_tcp_listener_accepted_closed(FlatTunnelTcpListenerManager *m, uint64_t peer, uint32_t channel) {
    size_t i;
    if (!m || !peer || !channel) return;
    for (i = 0; i < m->config.max_accepted_sockets; ++i)
        if (m->accepted[i].used && m->accepted[i].peer_id == peer && m->accepted[i].channel_id == channel) {
            memset(&m->accepted[i], 0, sizeof m->accepted[i]);
            if (m->accepted_count) m->accepted_count--;
            return;
        }
}
void flat_tunnel_tcp_listener_destroy(FlatTunnelTcpListenerManager *m) {
    size_t i; if (!m) return;
    for (i = 0; i < m->config.max_listeners; ++i) clear_listener(m, &m->listeners[i], 0);
    free(m->listeners); free(m->peers); free(m->accepted); free(m);
}
