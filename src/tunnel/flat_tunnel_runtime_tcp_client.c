#include "flat_tunnel_runtime_tcp_client.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define TCP_CLIENT_DEFAULT_WINDOW (64u * 1024u)
#define TCP_CLIENT_DEFAULT_PENDING_BYTES (256u * 1024u)
#define TCP_CLIENT_DEFAULT_PENDING_FRAMES 64u
#define TCP_CLIENT_DEFAULT_CHANNELS 128u
#define TCP_CLIENT_MAX_CREDIT UINT64_C(0x7fffffff)

typedef struct PendingFrame {
    unsigned char *data;
    size_t length;
    int eof;
    struct PendingFrame *next;
} PendingFrame;
typedef struct ClientChannel {
    uint32_t id;
    uint64_t socket_id;
    uint64_t send_credit;
    uint64_t receive_credit;
    uint64_t receive_consumed;
    uint64_t pending_window_credit;
    size_t pending_bytes;
    size_t pending_frames;
    int awaiting_event;
    int pending_close;
    int remote_eof_queued;
    int closed;
    PendingFrame *head, *tail;
    struct ClientChannel *next;
} ClientChannel;
struct FlatTunnelRuntimeTcpClient {
    FlatRuntimeVirtualTcp *tcp;
    FlatTunnelRuntimeTcpClientConfig config;
    FlatTunnelRuntimeTcpClientCallbacks callbacks;
    void *context;
    ClientChannel *channels;
    size_t channel_count;
    size_t pending_bytes;
    uint64_t session_send_credit;
    uint64_t session_receive_credit;
    uint64_t pending_session_window_credit;
    int session_receive_limited;
    int started;
    int transport_failed;
    unsigned long send_attempts;
    char send_debug[192];
};

static ClientChannel *find_channel(FlatTunnelRuntimeTcpClient *c, uint64_t id) {
    ClientChannel *p;
    if (!c || !id || id > UINT32_MAX) return NULL;
    for (p = c->channels; p; p = p->next) if (p->socket_id == id) return p;
    return NULL;
}
static void free_frames(PendingFrame *p) {
    while (p) { PendingFrame *n = p->next; free(p->data); free(p); p = n; }
}
static void remove_channel(FlatTunnelRuntimeTcpClient *c, ClientChannel *ch) {
    ClientChannel **link;
    for (link = &c->channels; *link; link = &(*link)->next) {
        if (*link == ch) {
            *link = ch->next;
            c->pending_bytes -= ch->pending_bytes;
            c->channel_count--;
            free_frames(ch->head);
            free(ch);
            return;
        }
    }
}
static int send_control(FlatTunnelRuntimeTcpClient *c, uint8_t type,
                        uint32_t channel, uint32_t credit) {
    FlatTunnelMessage m;
    memset(&m, 0, sizeof m);
    m.type = type; m.channel_id = channel; m.credit = credit;
    return c->callbacks.send_message(c->context, &m);
}
static int client_route(void *ctx, const char *host, uint16_t port) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    return c->callbacks.route ? c->callbacks.route(c->context, host, port) : 1;
}
static int client_open(void *ctx, uint64_t id, const char *host,
                       uint16_t port, uint32_t timeout_ms) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    FlatTunnelMessage m;
    ClientChannel *ch;
    size_t n;
    int rc;
    (void)timeout_ms;
    if (!c || !host || !(n = strlen(host)) || n > FLAT_TUNNEL_HOST_MAX ||
        id > UINT32_MAX || c->channel_count >= c->config.max_channels || find_channel(c, id)) return -1;
    ch = (ClientChannel *)calloc(1, sizeof *ch);
    if (!ch) return -1;
    ch->id = (uint32_t)id; ch->socket_id = id; ch->next = c->channels; c->channels = ch; c->channel_count++;
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_TCP_OPEN; m.channel_id = ch->id;
    m.host = (const unsigned char *)host; m.host_length = (uint16_t)n; m.port = port;
    rc = c->callbacks.send_message(c->context, &m);
    if (rc != 0) { remove_channel(c, ch); return -1; }
    return 0;
}
static int flush_window_credit(FlatTunnelRuntimeTcpClient *c, ClientChannel *ch);
static void flush_all_window_credit(FlatTunnelRuntimeTcpClient *c);
static int client_send(void *ctx, uint64_t id, const void *data, size_t length) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    ClientChannel *ch = find_channel(c, id);
    FlatTunnelMessage m;
    int rc;
    if (c) c->send_attempts++;
    if (!ch) {
        if (c) (void)snprintf(c->send_debug, sizeof c->send_debug,
            "tcpSend: channel missing socket=%llu channels=%lu attempt=%lu",
            (unsigned long long)id, (unsigned long)c->channel_count, c->send_attempts);
        return -1;
    }
    if (ch->closed || (!data && length) || !length || length > UINT32_MAX) {
        (void)snprintf(c->send_debug, sizeof c->send_debug,
            "tcpSend: invalid/closed channel=%u closed=%d data=%d length=%lu attempt=%lu",
            ch->id, ch->closed, data != NULL, (unsigned long)length, c->send_attempts);
        return -1;
    }
    (void)flush_window_credit(c, ch);
    if (ch->send_credit < length || c->session_send_credit < length) {
        (void)snprintf(c->send_debug, sizeof c->send_debug,
            "tcpSend: backpressure channel=%u channel_credit=%llu session_credit=%llu length=%lu attempt=%lu",
            ch->id, (unsigned long long)ch->send_credit,
            (unsigned long long)c->session_send_credit, (unsigned long)length, c->send_attempts);
        return 1;
    }
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_TCP_DATA; m.channel_id = ch->id;
    m.data = (const unsigned char *)data; m.data_length = (uint32_t)length;
    rc = c->callbacks.send_message(c->context, &m);
    if (rc == -2) {
        (void)snprintf(c->send_debug, sizeof c->send_debug,
            "tcpSend: WebSocket queue backpressure channel=%u length=%lu attempt=%lu",
            ch->id, (unsigned long)length, c->send_attempts);
        return 1;
    }
    if (rc != 0) {
        (void)snprintf(c->send_debug, sizeof c->send_debug,
            "tcpSend: FLT1 send callback failed rc=%d channel=%u length=%lu attempt=%lu",
            rc, ch->id, (unsigned long)length, c->send_attempts);
        return -1;
    }
    ch->send_credit -= length; c->session_send_credit -= length;
    (void)snprintf(c->send_debug, sizeof c->send_debug,
        "tcpSend: queued channel=%u channel_credit=%llu session_credit=%llu bytes=%lu attempt=%lu",
        ch->id, (unsigned long long)ch->send_credit,
        (unsigned long long)c->session_send_credit, (unsigned long)length, c->send_attempts);
    return 0;
}
static int client_shutdown(void *ctx, uint64_t id) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    ClientChannel *ch = find_channel(c, id);
    if (!ch || ch->closed) return -1;
    return send_control(c, FLAT_TUNNEL_TCP_SHUTDOWN_WRITE, ch->id, 0) == 0 ? 0 : -1;
}
static int client_close(void *ctx, uint64_t id) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    ClientChannel *ch = find_channel(c, id);
    int rc;
    if (!ch) return -1;
    ch->closed = 1;
    rc = c->transport_failed ? 0 : send_control(c, FLAT_TUNNEL_TCP_CLOSE, ch->id, 0);
    remove_channel(c, ch);
    return rc == 0 ? 0 : -1;
}
static void flush_receive(FlatTunnelRuntimeTcpClient *c, ClientChannel *ch) {
    while (ch && !ch->closed && !ch->awaiting_event && ch->head) {
        PendingFrame *f = ch->head;
        int rc = flat_runtime_virtual_tcp_remote_receive(c->tcp, ch->socket_id,
                    f->data, f->length, f->eof);
        if (rc == -2) return;
        if (rc != 0) {
            (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                    "receive", "transport", "unable to publish remote TCP data");
            remove_channel(c, ch);
            return;
        }
        ch->head = f->next; if (!ch->head) ch->tail = NULL;
        ch->pending_bytes -= f->length; c->pending_bytes -= f->length;
        ch->pending_frames--;
        ch->awaiting_event = 1;
        ch->receive_consumed = f->length;
        free(f->data); free(f);
    }
}
static int flush_window_credit(FlatTunnelRuntimeTcpClient *c, ClientChannel *ch) {
    while (ch && ch->pending_window_credit) {
        uint32_t part = ch->pending_window_credit > UINT32_MAX ?
            UINT32_MAX : (uint32_t)ch->pending_window_credit;
        int rc = send_control(c, FLAT_TUNNEL_WINDOW_UPDATE, ch->id, part);
        if (rc != 0) return rc == -2 ? 1 : -1;
        ch->pending_window_credit -= part;
    }
    return 0;
}
static void flush_all_window_credit(FlatTunnelRuntimeTcpClient *c) {
    ClientChannel *ch;
    if (!c) return;
    while (c->pending_session_window_credit) {
        uint32_t part = c->pending_session_window_credit > UINT32_MAX ?
            UINT32_MAX : (uint32_t)c->pending_session_window_credit;
        int rc = send_control(c, FLAT_TUNNEL_WINDOW_UPDATE, 0, part);
        if (rc != 0) break;
        c->pending_session_window_credit -= part;
    }
    for (ch = c->channels; ch; ch = ch->next)
        (void)flush_window_credit(c, ch);
}
static void client_event_consumed(void *ctx, uint64_t id) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    ClientChannel *ch = find_channel(c, id);
    uint64_t credit;
    if (!ch || ch->closed) return;
    if (ch->awaiting_event) {
        credit = ch->receive_consumed;
        ch->awaiting_event = 0; ch->receive_consumed = 0;
        if (credit > TCP_CLIENT_MAX_CREDIT ||
            ch->pending_window_credit > TCP_CLIENT_MAX_CREDIT - credit) {
            (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                    "flow-control", "limit", "remote TCP receive credit overflow");
            remove_channel(c, ch);
            return;
        }
        ch->pending_window_credit += credit;
        if (credit > TCP_CLIENT_MAX_CREDIT - ch->receive_credit) {
            (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                    "flow-control", "limit", "remote TCP receive window overflow");
            remove_channel(c, ch);
            return;
        }
        ch->receive_credit += credit;
        if (c->session_receive_limited) {
            if (credit > TCP_CLIENT_MAX_CREDIT - c->session_receive_credit ||
                credit > TCP_CLIENT_MAX_CREDIT - c->pending_session_window_credit) {
                (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                        "flow-control", "limit", "remote TCP session receive window overflow");
                remove_channel(c, ch);
                return;
            }
            c->session_receive_credit += credit;
            c->pending_session_window_credit += credit;
        }
    }
    flush_all_window_credit(c);
    if (ch->pending_close && !ch->awaiting_event && !ch->head) {
        ch->pending_close = 0;
        (void)flat_runtime_virtual_tcp_remote_close(c->tcp, ch->socket_id);
        remove_channel(c, ch);
        return;
    }
    flush_receive(c, ch);
}
static void client_resume(void *ctx, uint64_t id) {
    FlatTunnelRuntimeTcpClient *c = (FlatTunnelRuntimeTcpClient *)ctx;
    ClientChannel *ch = find_channel(c, id);
    if (ch && !ch->closed) {
        (void)flush_window_credit(c, ch);
        flush_receive(c, ch);
    }
}
static const FlatRuntimeVirtualTcpRemoteOps g_ops = {
    client_route, client_open, client_send, client_shutdown, client_close,
    client_resume, client_event_consumed
};
FlatTunnelRuntimeTcpClient *flat_tunnel_runtime_tcp_client_create(
    FlatRuntimeVirtualTcp *tcp, const FlatTunnelRuntimeTcpClientConfig *cfg,
    const FlatTunnelRuntimeTcpClientCallbacks *cb, void *context) {
    FlatTunnelRuntimeTcpClient *c;
    if (!tcp || !cb || !cb->send_message) return NULL;
    c = (FlatTunnelRuntimeTcpClient *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->tcp = tcp; c->callbacks = *cb; c->context = context;
    if (cfg) c->config = *cfg;
    if (!c->config.initial_receive_window_bytes) c->config.initial_receive_window_bytes = TCP_CLIENT_DEFAULT_WINDOW;
    if (!c->config.max_pending_receive_bytes) c->config.max_pending_receive_bytes = TCP_CLIENT_DEFAULT_PENDING_BYTES;
    if (!c->config.max_pending_receive_frames) c->config.max_pending_receive_frames = TCP_CLIENT_DEFAULT_PENDING_FRAMES;
    if (!c->config.max_channels) c->config.max_channels = TCP_CLIENT_DEFAULT_CHANNELS;
    if (c->config.initial_receive_window_bytes > TCP_CLIENT_MAX_CREDIT ||
        c->config.max_pending_receive_frames > 65536u ||
        c->config.max_channels > 65536u) { free(c); return NULL; }
    if (flat_runtime_virtual_tcp_set_remote_ops(tcp, &g_ops, c) != 0) { free(c); return NULL; }
    return c;
}
void flat_tunnel_runtime_tcp_client_destroy(FlatTunnelRuntimeTcpClient *c) {
    ClientChannel *ch;
    if (!c) return;
    /* The per-execution runtime is about to be destroyed. Close relay-side
     * channels while the persistent WebSocket is still available, then detach
     * callbacks before the runtime destroys its virtual TCP adapter. */
    ch = c->channels;
    while (ch) {
        ClientChannel *next = ch->next;
        (void)send_control(c, FLAT_TUNNEL_TCP_CLOSE, ch->id, 0);
        free_frames(ch->head);
        free(ch);
        ch = next;
    }
    c->channels = NULL;
    c->channel_count = 0;
    c->pending_bytes = 0;
    (void)flat_runtime_virtual_tcp_set_remote_ops(c->tcp, NULL, NULL);
    free(c);
}
const FlatRuntimeVirtualTcpRemoteOps *flat_tunnel_runtime_tcp_client_ops(void) { return &g_ops; }
int flat_tunnel_runtime_tcp_client_start(FlatTunnelRuntimeTcpClient *c) {
    if (!c || c->started) return -1;
    c->started = 1;
    c->session_receive_limited = c->config.initial_session_window_bytes != 0;
    c->session_receive_credit = c->session_receive_limited ?
        c->config.initial_session_window_bytes : TCP_CLIENT_MAX_CREDIT;
    if (c->config.initial_session_window_bytes &&
        send_control(c, FLAT_TUNNEL_WINDOW_UPDATE, 0, c->config.initial_session_window_bytes) != 0) {
        c->started = 0; c->session_receive_credit = 0; return -1;
    }
    return 0;
}
int flat_tunnel_runtime_tcp_client_restart(FlatTunnelRuntimeTcpClient *c) {
    if (!c || c->channel_count != 0 || c->channels != NULL) return -1;
    c->started = 0;
    c->transport_failed = 0;
    c->session_send_credit = 0;
    c->session_receive_credit = 0;
    c->pending_session_window_credit = 0;
    c->pending_bytes = 0;
    c->session_receive_limited = 0;
    return flat_tunnel_runtime_tcp_client_start(c);
}
int flat_tunnel_runtime_tcp_client_message(FlatTunnelRuntimeTcpClient *c,
                                            const FlatTunnelMessage *m) {
    ClientChannel *ch;
    if (!c || !m || !c->started) return -1;
    flush_all_window_credit(c);
    if (m->type == FLAT_TUNNEL_WINDOW_UPDATE) {
        if (!m->credit) return -1;
        if (!m->channel_id) {
            if (c->session_send_credit > TCP_CLIENT_MAX_CREDIT - m->credit) return -1;
            c->session_send_credit += m->credit;
            return 0;
        }
        ch = find_channel(c, m->channel_id);
        if (!ch || ch->send_credit > TCP_CLIENT_MAX_CREDIT - m->credit) return -1;
        ch->send_credit += m->credit; return 0;
    }
    ch = find_channel(c, m->channel_id);
    if (!ch) return 1;
    if (m->type == FLAT_TUNNEL_TCP_OPENED) {
        if (m->status != 0) {
            (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                "connect", "remote", m->error_length ? "remote destination refused connection" : "remote TCP open failed");
            remove_channel(c, ch); return 0;
        }
        if (flat_runtime_virtual_tcp_remote_open(c->tcp, ch->socket_id) != 0) return -1;
        ch->receive_credit = c->config.initial_receive_window_bytes;
        if (send_control(c, FLAT_TUNNEL_WINDOW_UPDATE, ch->id,
                         (uint32_t)c->config.initial_receive_window_bytes) != 0) return -1;
        return 0;
    }
    if (m->type == FLAT_TUNNEL_TCP_DATA || m->type == FLAT_TUNNEL_TCP_SHUTDOWN_WRITE) {
        PendingFrame *f;
        size_t length = m->type == FLAT_TUNNEL_TCP_DATA ? m->data_length : 0;
        int eof = m->type == FLAT_TUNNEL_TCP_SHUTDOWN_WRITE;
        if (ch->remote_eof_queued) return -1;
        if (length && (length > ch->receive_credit ||
            (c->session_receive_limited && length > c->session_receive_credit))) return -1;
        if ((!m->data && length) ||
            c->pending_bytes > c->config.max_pending_receive_bytes ||
            length > c->config.max_pending_receive_bytes - c->pending_bytes ||
            ch->pending_frames >= c->config.max_pending_receive_frames) return -2;
        f = (PendingFrame *)calloc(1, sizeof *f);
        if (!f) return -2;
        if (length) {
            f->data = (unsigned char *)malloc(length);
            if (!f->data) { free(f); return -2; }
            memcpy(f->data, m->data, length);
        }
        f->length = length; f->eof = eof;
        if (eof) ch->remote_eof_queued = 1;
        if (ch->tail) ch->tail->next = f; else ch->head = f;
        ch->tail = f; ch->pending_frames++; ch->pending_bytes += length; c->pending_bytes += length;
        ch->receive_credit -= length;
        if (c->session_receive_limited) c->session_receive_credit -= length;
        flush_receive(c, ch);
        return 0;
    }
    if (m->type == FLAT_TUNNEL_TCP_CLOSE) {
        ch->pending_close = 1;
        if (!ch->remote_eof_queued) {
            PendingFrame *f = (PendingFrame *)calloc(1, sizeof *f);
            if (!f) return -2;
            f->eof = 1; ch->remote_eof_queued = 1;
            if (ch->tail) ch->tail->next = f; else ch->head = f;
            ch->tail = f; ch->pending_frames++;
        }
        if (!ch->awaiting_event && !ch->head) {
            (void)flat_runtime_virtual_tcp_remote_close(c->tcp, ch->socket_id);
            remove_channel(c, ch);
            return 0;
        }
        flush_receive(c, ch);
        return 0;
    }
    if (m->type == FLAT_TUNNEL_ERROR) {
        (void)flat_runtime_virtual_tcp_remote_fail(c->tcp, ch->socket_id,
                "remote", "protocol", "remote tunnel reported a channel error");
        remove_channel(c, ch); return 0;
    }
    return 1;
}
size_t flat_tunnel_runtime_tcp_client_channels(const FlatTunnelRuntimeTcpClient *c) { return c ? c->channel_count : 0; }
size_t flat_tunnel_runtime_tcp_client_pending_bytes(const FlatTunnelRuntimeTcpClient *c) { return c ? c->pending_bytes : 0; }
const char *flat_tunnel_runtime_tcp_client_send_debug(const FlatTunnelRuntimeTcpClient *c) {
    return c ? c->send_debug : "";
}

void flat_tunnel_runtime_tcp_client_transport_failed(FlatTunnelRuntimeTcpClient *c,
                                                       const char *message) {
    if (!c) return;
    /* Do not re-enter the WebSocket adapter from one of its callbacks. */
    c->transport_failed = 1;
    while (c->channels) {
        ClientChannel *ch = c->channels;
        uint64_t socket_id = ch->socket_id;
        if (flat_runtime_virtual_tcp_remote_fail(c->tcp, socket_id,
                "transport", "disconnected",
                message ? message : "Remote Tunnel connection was lost") != 0) {
            ch = find_channel(c, socket_id);
            if (ch) remove_channel(c, ch);
        }
    }
}
