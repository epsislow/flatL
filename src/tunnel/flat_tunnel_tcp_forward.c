#include "flat_tunnel_tcp_forward.h"
#include <stdlib.h>
#include <string.h>

#define FORWARD_MAX_CHANNELS 4096u
#define FORWARD_MAX_CHANNEL_BUFFER (16u * 1024u * 1024u)
#define FORWARD_MAX_TOTAL_BUFFER (256u * 1024u * 1024u)
#define FORWARD_MAX_IO_BUDGET (1024u * 1024u)
#define FORWARD_CHUNK 16384u

typedef struct ForwardPeerWindow {
    uint64_t peer_id;
    uint64_t peer_send_credit;
    uint64_t local_receive_credit;
    size_t to_peer_queued;
    int advertised;
    int used;
} ForwardPeerWindow;

typedef struct ForwardSlot {
    uint64_t peer_id;
    uint32_t channel_id;
    FlatTcpDescriptor socket;
    FlatTcpBuffer *to_socket;
    FlatTcpBuffer *to_peer;
    size_t queued;
    int peer_write_closed;
    int remote_read_closed;
    int socket_write_shutdown;
    int peer_shutdown_notified;
    uint64_t peer_send_credit;
    uint64_t local_receive_credit;
    int used;
} ForwardSlot;

struct FlatTunnelTcpForwarder {
    ForwardSlot *slots;
    size_t capacity;
    size_t per_channel_capacity;
    size_t total_capacity;
    size_t io_budget;
    size_t window_bytes;
    size_t session_window_bytes;
    ForwardPeerWindow *peers;
    size_t buffered;
    size_t used;
    FlatTunnelTcpForwardCallbacks callbacks;
    void *callback_context;
};

static ForwardSlot *find_slot(FlatTunnelTcpForwarder *f, uint64_t peer, uint32_t channel) {
    size_t i;
    if (!f) return NULL;
    for (i = 0; i < f->capacity; ++i)
        if (f->slots[i].used && f->slots[i].peer_id == peer && f->slots[i].channel_id == channel)
            return &f->slots[i];
    return NULL;
}
static ForwardPeerWindow *find_peer_window(FlatTunnelTcpForwarder *f, uint64_t peer) {
    size_t i;
    if (!f || !peer) return NULL;
    for (i = 0; i < f->capacity; ++i)
        if (f->peers[i].used && f->peers[i].peer_id == peer) return &f->peers[i];
    return NULL;
}
static ForwardPeerWindow *get_peer_window(FlatTunnelTcpForwarder *f, uint64_t peer) {
    size_t i;
    ForwardPeerWindow *p = find_peer_window(f, peer);
    if (p) return p;
    for (i = 0; i < f->capacity; ++i) if (!f->peers[i].used) {
        p = &f->peers[i]; memset(p, 0, sizeof *p); p->used = 1; p->peer_id = peer;
        p->local_receive_credit = f->session_window_bytes;
        return p;
    }
    return NULL;
}
static size_t peer_channel_count(const FlatTunnelTcpForwarder *f, uint64_t peer) {
    size_t i, n = 0;
    for (i = 0; i < f->capacity; ++i)
        if (f->slots[i].used && f->slots[i].peer_id == peer) n++;
    return n;
}
static ForwardSlot *free_slot(FlatTunnelTcpForwarder *f) {
    size_t i;
    for (i = 0; i < f->capacity; ++i) if (!f->slots[i].used) return &f->slots[i];
    return NULL;
}
static void slot_release(FlatTunnelTcpForwarder *f, ForwardSlot *s,
                         FlatTunnelTcpForwardEvent event, const char *error) {
    uint64_t peer; uint32_t channel; size_t discarded_to_socket = 0;
    if (!f || !s || !s->used) return;
    peer = s->peer_id; channel = s->channel_id;
    discarded_to_socket = flat_tcp_buffer_size(s->to_socket);
    if (f->buffered >= s->queued) f->buffered -= s->queued; else f->buffered = 0;
    if (f->session_window_bytes) {
        ForwardPeerWindow *pw = find_peer_window(f, peer);
        size_t staged = flat_tcp_buffer_size(s->to_peer);
        if (pw && pw->to_peer_queued >= staged) pw->to_peer_queued -= staged;
        else if (pw) pw->to_peer_queued = 0;
    }
    flat_tcp_buffer_destroy(s->to_socket);
    flat_tcp_buffer_destroy(s->to_peer);
    if (s->socket != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(s->socket);
    memset(s, 0, sizeof *s);
    s->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    if (f->used) f->used--;
    if (f->session_window_bytes) {
        ForwardPeerWindow *pw = find_peer_window(f, peer);
        size_t remaining = peer_channel_count(f, peer);
        if (pw && remaining == 0) memset(pw, 0, sizeof *pw);
        else if (pw) {
            /* Bytes accepted from the peer but discarded with this channel
             * must return to the shared session receive window. */
            if (discarded_to_socket &&
                (uint64_t)discarded_to_socket <= (uint64_t)f->session_window_bytes - pw->local_receive_credit &&
                f->callbacks.send_window_update(f->callback_context, peer, 0, (uint32_t)discarded_to_socket) == 0)
                pw->local_receive_credit += (uint64_t)discarded_to_socket;
        }
    }
    if (f->callbacks.on_event) f->callbacks.on_event(f->callback_context, peer, channel, event, error);
}
static int reserve_append(FlatTunnelTcpForwarder *f, ForwardSlot *s,
                          FlatTcpBuffer *buffer, const void *data, size_t length) {
    int rc;
    if (!length) return 0;
    if (length > f->total_capacity - f->buffered) return 1;
    rc = flat_tcp_buffer_append(buffer, data, length);
    if (rc != 0) return rc;
    s->queued += length; f->buffered += length;
    if (f->session_window_bytes && buffer == s->to_peer) {
        ForwardPeerWindow *pw = find_peer_window(f, s->peer_id);
        if (pw) pw->to_peer_queued += length;
    }
    return 0;
}
static void consume(FlatTunnelTcpForwarder *f, ForwardSlot *s,
                    FlatTcpBuffer *buffer, size_t length) {
    unsigned char scratch[FORWARD_CHUNK];
    while (length) {
        size_t n = length > sizeof scratch ? sizeof scratch : length;
        size_t got = flat_tcp_buffer_read(buffer, scratch, n);
        if (!got) break;
        length -= got;
        s->queued -= got; f->buffered -= got;
        if (f->session_window_bytes && buffer == s->to_peer) {
            ForwardPeerWindow *pw = find_peer_window(f, s->peer_id);
            if (pw && pw->to_peer_queued >= got) pw->to_peer_queued -= got;
            else if (pw) pw->to_peer_queued = 0;
        }
    }
}

FlatTunnelTcpForwarder *flat_tunnel_tcp_forward_create(
    const FlatTunnelTcpForwardConfig *config,
    const FlatTunnelTcpForwardCallbacks *callbacks, void *callback_context) {
    FlatTunnelTcpForwarder *f;
    if (!config || !callbacks || !callbacks->send_data || !callbacks->send_shutdown_write ||
        !config->max_channels || config->max_channels > FORWARD_MAX_CHANNELS ||
        !config->per_channel_buffer_bytes || config->per_channel_buffer_bytes > FORWARD_MAX_CHANNEL_BUFFER ||
        !config->total_buffer_bytes || config->total_buffer_bytes > FORWARD_MAX_TOTAL_BUFFER ||
        config->total_buffer_bytes < config->per_channel_buffer_bytes ||
        config->window_bytes > FORWARD_MAX_CHANNEL_BUFFER ||
        config->session_window_bytes > FORWARD_MAX_TOTAL_BUFFER ||
        (config->session_window_bytes && (!config->window_bytes)) ||
        (config->window_bytes && config->window_bytes > config->per_channel_buffer_bytes) ||
        !config->io_budget_bytes || config->io_budget_bytes > FORWARD_MAX_IO_BUDGET ||
        (config->window_bytes && !callbacks->send_window_update)) return NULL;
    f = (FlatTunnelTcpForwarder *)calloc(1, sizeof *f);
    if (!f) return NULL;
    f->slots = (ForwardSlot *)calloc(config->max_channels, sizeof *f->slots);
    f->peers = (ForwardPeerWindow *)calloc(config->max_channels, sizeof *f->peers);
    if (!f->slots || !f->peers) { free(f->slots); free(f->peers); free(f); return NULL; }
    f->capacity = config->max_channels;
    f->per_channel_capacity = config->per_channel_buffer_bytes;
    f->total_capacity = config->total_buffer_bytes;
    f->io_budget = config->io_budget_bytes;
    f->window_bytes = config->window_bytes;
    f->session_window_bytes = config->session_window_bytes;
    f->callbacks = *callbacks;
    f->callback_context = callback_context;
    return f;
}

int flat_tunnel_tcp_forward_attach(FlatTunnelTcpForwarder *f, uint64_t peer,
                                   uint32_t channel, FlatTcpDescriptor socket) {
    ForwardSlot *s;
    if (!f || !peer || !channel || socket == FLAT_TCP_INVALID_DESCRIPTOR) return -1;
    if (find_slot(f, peer, channel)) return 1;
    s = free_slot(f); if (!s) return 1;
    memset(s, 0, sizeof *s);
    s->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    s->to_socket = flat_tcp_buffer_create(f->per_channel_capacity);
    s->to_peer = flat_tcp_buffer_create(f->per_channel_capacity);
    if (!s->to_socket || !s->to_peer) {
        flat_tcp_buffer_destroy(s->to_socket); flat_tcp_buffer_destroy(s->to_peer); return -1;
    }
    if (f->session_window_bytes && !get_peer_window(f, peer)) {
        flat_tcp_buffer_destroy(s->to_socket); flat_tcp_buffer_destroy(s->to_peer); return 1;
    }
    s->peer_id = peer; s->channel_id = channel; s->socket = socket; s->used = 1;
    if (f->window_bytes) s->local_receive_credit = f->window_bytes;
    f->used++;
    return 0;
}

int flat_tunnel_tcp_forward_peer_data(FlatTunnelTcpForwarder *f, uint64_t peer,
                                      uint32_t channel, const unsigned char *data, size_t length) {
    ForwardSlot *s = find_slot(f, peer, channel);
    if (!s || (!data && length) || s->peer_write_closed || length > f->per_channel_capacity) return -1;
    if (f->window_bytes && (uint64_t)length > s->local_receive_credit) return -1;
    if (f->session_window_bytes) {
        ForwardPeerWindow *pw = find_peer_window(f, peer);
        if (!pw || (uint64_t)length > pw->local_receive_credit) return -1;
    }
    { int rc = reserve_append(f, s, s->to_socket, data, length);
      if (rc == 0 && f->window_bytes) s->local_receive_credit -= (uint64_t)length;
      if (rc == 0 && f->session_window_bytes) { ForwardPeerWindow *pw = find_peer_window(f, peer); pw->local_receive_credit -= (uint64_t)length; }
      return rc; }
}
int flat_tunnel_tcp_forward_add_peer_credit(FlatTunnelTcpForwarder *f,
                                             uint64_t peer, uint32_t channel,
                                             uint32_t credit) {
    ForwardSlot *s;
    if (!f || !peer || !credit) return -1;
    if (channel == 0) {
        ForwardPeerWindow *pw = find_peer_window(f, peer);
        if (!f->session_window_bytes || !pw || (uint64_t)credit > (uint64_t)f->session_window_bytes - pw->peer_send_credit) return -1;
        pw->peer_send_credit += credit; return 0;
    }
    s = find_slot(f, peer, channel);
    if (!s) return -1;
    if (!f->window_bytes) return 0;
    if ((uint64_t)credit > (uint64_t)f->window_bytes - s->peer_send_credit) return -1;
    s->peer_send_credit += credit;
    return 0;
}
int flat_tunnel_tcp_forward_advertise_session_window(FlatTunnelTcpForwarder *f, uint64_t peer) {
    ForwardPeerWindow *pw;
    int rc;
    if (!f || !peer || !f->session_window_bytes) return -1;
    pw = find_peer_window(f, peer);
    if (!pw) return -1;
    if (pw->advertised) return 0;
    rc = f->callbacks.send_window_update(f->callback_context, peer, 0, (uint32_t)f->session_window_bytes);
    if (rc == 0) pw->advertised = 1;
    return rc;
}

int flat_tunnel_tcp_forward_peer_shutdown_write(FlatTunnelTcpForwarder *f,
                                                uint64_t peer, uint32_t channel) {
    ForwardSlot *s = find_slot(f, peer, channel);
    if (!s) return -1;
    s->peer_write_closed = 1;
    return 0;
}

size_t flat_tunnel_tcp_forward_poll(FlatTunnelTcpForwarder *f) {
    size_t i, work = 0;
    unsigned char scratch[FORWARD_CHUNK];
    if (!f) return 0;
    for (i = 0; i < f->capacity; ++i) {
        ForwardSlot *s = &f->slots[i];
        size_t budget;
        if (!s->used) continue;
        budget = f->io_budget;
        /* Flush peer -> destination. Socket writes may be partial. */
        while (budget && flat_tcp_buffer_size(s->to_socket)) {
            size_t n = flat_tcp_buffer_peek(s->to_socket, scratch,
                budget < sizeof scratch ? budget : sizeof scratch);
            long wr = flat_tcp_socket_write(s->socket, scratch, n);
            if (wr == FLAT_TCP_IO_WOULD_BLOCK) break;
            if (wr <= 0) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "destination TCP write failed"); work++; break; }
            consume(f, s, s->to_socket, (size_t)wr); budget -= (size_t)wr; work++;
            if (f->window_bytes) {
                int urc;
                if ((uint64_t)wr > (uint64_t)f->window_bytes - s->local_receive_credit) {
                    slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "receive window accounting overflow"); work++; break;
                }
                urc = f->callbacks.send_window_update ?
                    f->callbacks.send_window_update(f->callback_context, s->peer_id, s->channel_id, (uint32_t)wr) : -1;
                if (urc != 0) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "unable to queue WINDOW_UPDATE"); work++; break; }
                s->local_receive_credit += (uint64_t)wr;
            }
            if (f->session_window_bytes) {
                ForwardPeerWindow *pw = find_peer_window(f, s->peer_id);
                int src;
                if (!pw || (uint64_t)wr > (uint64_t)f->session_window_bytes - pw->local_receive_credit) {
                    slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "session receive window accounting overflow"); work++; break;
                }
                src = f->callbacks.send_window_update(f->callback_context, s->peer_id, 0, (uint32_t)wr);
                if (src != 0) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "unable to queue session WINDOW_UPDATE"); work++; break; }
                pw->local_receive_credit += (uint64_t)wr;
            }
        }
        if (!s->used) continue;
        if (s->peer_write_closed && !s->socket_write_shutdown && flat_tcp_buffer_size(s->to_socket) == 0) {
            if (flat_tcp_socket_shutdown_write(s->socket) != 0) {
                slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "destination TCP half-close failed"); work++; continue;
            }
            s->socket_write_shutdown = 1; work++;
        }
        /* Flush destination -> peer. Callback must copy synchronously. */
        while (budget && flat_tcp_buffer_size(s->to_peer)) {
            size_t n = flat_tcp_buffer_peek(s->to_peer, scratch,
                budget < sizeof scratch ? budget : sizeof scratch);
            if (f->window_bytes && (uint64_t)n > s->peer_send_credit) n = (size_t)s->peer_send_credit;
            if (f->session_window_bytes) { ForwardPeerWindow *pw = find_peer_window(f, s->peer_id); uint64_t available = pw && pw->peer_send_credit > pw->to_peer_queued ? pw->peer_send_credit - pw->to_peer_queued : 0; if ((uint64_t)n > available) n = (size_t)available; }
            if (!n) break;
            int rc = f->callbacks.send_data(f->callback_context, s->peer_id, s->channel_id, scratch, n);
            if (rc == 1) break;
            if (rc < 0) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "unable to queue TCP_DATA to peer"); work++; break; }
            consume(f, s, s->to_peer, n); budget -= n;
            if (f->window_bytes) s->peer_send_credit -= (uint64_t)n;
            if (f->session_window_bytes) { ForwardPeerWindow *pw = find_peer_window(f, s->peer_id); if (pw) pw->peer_send_credit -= (uint64_t)n; }
            work++;
        }
        if (!s->used) continue;
        if (s->remote_read_closed && flat_tcp_buffer_size(s->to_peer) == 0 && !s->peer_shutdown_notified) {
            int rc = f->callbacks.send_shutdown_write(f->callback_context, s->peer_id, s->channel_id);
            if (rc < 0) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "unable to queue TCP_SHUTDOWN_WRITE"); work++; continue; }
            if (rc == 0) { s->peer_shutdown_notified = 1; work++; }
        }
        if (!s->used) continue;
        /* Read destination only when the bounded peer queue has room. */
        if (!s->remote_read_closed && budget && (!f->window_bytes || s->peer_send_credit > flat_tcp_buffer_size(s->to_peer)) && (!f->session_window_bytes || (find_peer_window(f, s->peer_id)->peer_send_credit > find_peer_window(f, s->peer_id)->to_peer_queued)) && flat_tcp_buffer_size(s->to_peer) < f->per_channel_capacity &&
            f->buffered < f->total_capacity) {
            size_t room = f->per_channel_capacity - flat_tcp_buffer_size(s->to_peer);
            size_t global_room = f->total_capacity - f->buffered;
            size_t n = budget;
            long rd;
            if (n > sizeof scratch) n = sizeof scratch;
            if (n > room) n = room;
            if (n > global_room) n = global_room;
            if (f->window_bytes) { size_t credit_room = s->peer_send_credit > flat_tcp_buffer_size(s->to_peer) ? (size_t)(s->peer_send_credit - flat_tcp_buffer_size(s->to_peer)) : 0; if (n > credit_room) n = credit_room; }
            if (f->session_window_bytes) { ForwardPeerWindow *pw = find_peer_window(f, s->peer_id); size_t credit_room = pw && pw->peer_send_credit > pw->to_peer_queued ? (size_t)(pw->peer_send_credit - pw->to_peer_queued) : 0; if (n > credit_room) n = credit_room; }
            if (n) {
                rd = flat_tcp_socket_read(s->socket, scratch, n);
                if (rd > 0) {
                    if (reserve_append(f, s, s->to_peer, scratch, (size_t)rd) != 0) {
                        slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "TCP forwarding buffer accounting failed"); work++; continue;
                    }
                    work++;
                } else if (rd == FLAT_TCP_IO_EOF) { s->remote_read_closed = 1; work++; }
                else if (rd == FLAT_TCP_IO_ERROR) { slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_ERROR, "destination TCP read failed"); work++; continue; }
            }
        }
        if (s->used && s->peer_write_closed && s->remote_read_closed &&
            flat_tcp_buffer_size(s->to_socket) == 0 && flat_tcp_buffer_size(s->to_peer) == 0 &&
            s->peer_shutdown_notified) {
            slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_CLOSED, NULL); work++;
        }
    }
    return work;
}

void flat_tunnel_tcp_forward_close(FlatTunnelTcpForwarder *f, uint64_t peer, uint32_t channel) {
    ForwardSlot *s = find_slot(f, peer, channel);
    if (s) slot_release(f, s, FLAT_TUNNEL_TCP_FORWARD_CLOSED, NULL);
}
void flat_tunnel_tcp_forward_peer_closed(FlatTunnelTcpForwarder *f, uint64_t peer) {
    size_t i;
    if (!f || !peer) return;
    for (i = 0; i < f->capacity; ++i)
        if (f->slots[i].used && f->slots[i].peer_id == peer)
            slot_release(f, &f->slots[i], FLAT_TUNNEL_TCP_FORWARD_CLOSED, NULL);
}
size_t flat_tunnel_tcp_forward_channels(const FlatTunnelTcpForwarder *f) { return f ? f->used : 0; }
size_t flat_tunnel_tcp_forward_buffered(const FlatTunnelTcpForwarder *f) { return f ? f->buffered : 0; }
void flat_tunnel_tcp_forward_destroy(FlatTunnelTcpForwarder *f) {
    size_t i;
    if (!f) return;
    for (i = 0; i < f->capacity; ++i)
        if (f->slots[i].used) slot_release(f, &f->slots[i], FLAT_TUNNEL_TCP_FORWARD_CLOSED, NULL);
    free(f->slots); free(f->peers); free(f);
}
