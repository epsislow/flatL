#include "flat_tunnel_tcp_bridge.h"
#include <stdlib.h>
#include <string.h>

struct FlatTunnelTcpBridge {
    FlatTunnelTcpOpenManager *open;
    FlatTunnelTcpForwarder *forward;
    FlatTunnelTcpListenerManager *listener;
    FlatTunnelUdpBridge *udp;
    FlatTunnelTcpBridgeCallbacks callbacks;
    void *context;
    int closing_forward;
    size_t forward_window_bytes;
    uint64_t suppress_close_peer;
    uint32_t suppress_close_channel;
    uint64_t suppress_all_peer_close;
};

static int send_control(FlatTunnelTcpBridge *b, uint64_t peer,
                        uint32_t channel, uint8_t type, uint16_t status, uint16_t port,
                        const char *error) {
    FlatTunnelMessage m;
    size_t n = error ? strlen(error) : 0;
    memset(&m, 0, sizeof m);
    m.type = type; m.channel_id = channel; m.status = status; m.port = port;
    m.error = (const unsigned char *)error;
    m.error_length = (uint16_t)n;
    return b->callbacks.send_message(b->context, peer, &m);
}

static int forward_send_data(void *context, uint64_t peer, uint32_t channel,
                             const unsigned char *data, size_t length) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    FlatTunnelMessage m;
    memset(&m, 0, sizeof m);
    int rc;
    m.type = FLAT_TUNNEL_TCP_DATA; m.channel_id = channel;
    m.data = data; m.data_length = (uint32_t)length;
    rc = b->callbacks.send_message(b->context, peer, &m);
    /* Relay's bounded queue uses -2; the forwarder contract uses 1 for
     * retryable backpressure and retains the unsent bytes in that case. */
    return rc == -2 ? 1 : rc;
}

static int forward_send_window_update(void *context, uint64_t peer, uint32_t channel,
                                      uint32_t credit) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    FlatTunnelMessage m;
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_WINDOW_UPDATE; m.channel_id = channel; m.credit = credit;
    return b->callbacks.send_message(b->context, peer, &m);
}

static int forward_send_shutdown(void *context, uint64_t peer, uint32_t channel) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    FlatTunnelMessage m;
    memset(&m, 0, sizeof m);
    int rc;
    m.type = FLAT_TUNNEL_TCP_SHUTDOWN_WRITE; m.channel_id = channel;
    rc = b->callbacks.send_message(b->context, peer, &m);
    return rc == -2 ? 1 : rc;
}

static void forward_event(void *context, uint64_t peer, uint32_t channel,
                          FlatTunnelTcpForwardEvent event, const char *error) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    const char *name = event == FLAT_TUNNEL_TCP_FORWARD_CLOSED ? "closed" :
                       event == FLAT_TUNNEL_TCP_FORWARD_REMOTE_EOF ? "remote-eof" : "error";
    if (b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, channel, name, error);
    if (event == FLAT_TUNNEL_TCP_FORWARD_CLOSED || event == FLAT_TUNNEL_TCP_FORWARD_ERROR) {
        if (b->listener) flat_tunnel_tcp_listener_accepted_closed(b->listener, peer, channel);
        b->closing_forward = 1;
        if (b->suppress_all_peer_close != peer &&
            !(b->suppress_close_peer == peer && b->suppress_close_channel == channel))
            (void)send_control(b, peer, channel, FLAT_TUNNEL_TCP_CLOSE, 0, 0, NULL);
        flat_tunnel_tcp_open_close_channel(b->open, peer, channel);
        b->closing_forward = 0;
    }
}

static int listener_accepted(void *context, uint64_t peer, uint32_t listener_channel,
                             uint32_t peer_channel, FlatTcpDescriptor socket,
                             const FlatTcpAddress *remote) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    FlatTunnelMessage m;
    char host[64];
    int rc;
    if (!b || !remote || flat_tcp_address_format(remote, host, sizeof host) != 0) return -1;
    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_TCP_ACCEPTED; m.channel_id = listener_channel;
    m.related_channel_id = peer_channel; m.host = (const unsigned char *)host;
    m.host_length = (uint16_t)strlen(host); m.port = remote->port;
    rc = b->callbacks.send_message(b->context, peer, &m);
    if (rc != 0) return -1;
    if (flat_tunnel_tcp_forward_attach(b->forward, peer, peer_channel, socket) != 0) {
        memset(&m, 0, sizeof m); m.type = FLAT_TUNNEL_TCP_CLOSE; m.channel_id = peer_channel;
        (void)b->callbacks.send_message(b->context, peer, &m);
        return -1;
    }
    if (b->forward_window_bytes) {
        uint32_t window = (uint32_t)b->forward_window_bytes;
        if (flat_tunnel_tcp_forward_advertise_session_window(b->forward, peer) != 0 ||
            forward_send_window_update(b, peer, peer_channel, window) != 0) {
            flat_tunnel_tcp_forward_close(b->forward, peer, peer_channel);
            return 0;
        }
    }
    if (b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, peer_channel, "accepted", NULL);
    return 0;
}

static void listener_result(void *context, uint64_t peer, uint32_t channel,
                            int status, uint16_t port, const char *error) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    (void)send_control(b, peer, channel, FLAT_TUNNEL_TCP_LISTENED,
                       status ? 1u : 0u, port, error);
}

static void listener_stopped(void *context, uint64_t peer, uint32_t channel) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    if (b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, channel, "listener-stopped", NULL);
}

static void open_result(void *context, uint64_t peer, uint32_t channel,
                        FlatTunnelTcpOpenStatus status, const char *error,
                        FlatTcpDescriptor socket, const FlatTcpAddress *remote) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    int rc;
    (void)remote;
    if (status == FLAT_TUNNEL_TCP_OPEN_OK && socket != FLAT_TCP_INVALID_DESCRIPTOR) {
        rc = flat_tunnel_tcp_forward_attach(b->forward, peer, channel, socket);
        if (rc == 0) {
            rc = send_control(b, peer, channel, FLAT_TUNNEL_TCP_OPENED, 0, remote ? remote->port : 0, NULL);
            if (rc == 0 && b->forward) {
                /* Advertise the bounded peer->destination receive window only
                 * after TCP_OPENED has been queued. */
                uint32_t window = (uint32_t)b->forward_window_bytes;
                if (b->forward_window_bytes &&
                    flat_tunnel_tcp_forward_advertise_session_window(b->forward, peer) != 0) {
                    flat_tunnel_tcp_forward_close(b->forward, peer, channel);
                    return;
                }
                if (window && forward_send_window_update(b, peer, channel, window) != 0) {
                    flat_tunnel_tcp_forward_close(b->forward, peer, channel);
                    return;
                }
            }
            if (rc == 0) {
                if (b->callbacks.on_channel_event)
                    b->callbacks.on_channel_event(b->context, peer, channel, "opened", NULL);
                return;
            }
            flat_tunnel_tcp_forward_close(b->forward, peer, channel);
            (void)send_control(b, peer, channel, FLAT_TUNNEL_TCP_CLOSE, 0, 0, NULL);
            return;
        }
        (void)flat_tcp_socket_close(socket);
        status = FLAT_TUNNEL_TCP_OPEN_FAILED;
        error = "unable to attach destination socket";
    }
    (void)send_control(b, peer, channel, FLAT_TUNNEL_TCP_OPENED,
                       status == FLAT_TUNNEL_TCP_OPEN_TIMEOUT ? 2u : 1u, 0,
                       error ? error : "destination connection failed");
    if (b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, channel, "open-failed", error);
}

static void open_channel_close(void *context, uint64_t peer, uint32_t channel) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    if (!b->closing_forward) {
        b->suppress_close_peer = peer; b->suppress_close_channel = channel;
        flat_tunnel_tcp_forward_close(b->forward, peer, channel);
        b->suppress_close_peer = 0; b->suppress_close_channel = 0;
    }
}

static int udp_send_message(void *context, uint64_t peer, const FlatTunnelMessage *message) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    int rc = b->callbacks.send_message(b->context, peer, message);
    return (rc == -2 || rc == 1) ? -2 : rc;
}
static void udp_channel_event(void *context, uint64_t peer, uint32_t channel,
                              const char *event, const char *error) {
    FlatTunnelTcpBridge *b = (FlatTunnelTcpBridge *)context;
    if (b && b->callbacks.on_channel_event)
        b->callbacks.on_channel_event(b->context, peer, channel, event, error);
}

FlatTunnelTcpBridge *flat_tunnel_tcp_bridge_create(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTunnelTcpBridgeConfig *config,
    const FlatTunnelTcpBridgeCallbacks *callbacks, void *callback_context) {
    FlatTunnelTcpBridge *b;
    FlatTunnelTcpOpenCallbacks oc;
    FlatTunnelTcpForwardCallbacks fc;
    if (!policy || !config || !callbacks || !callbacks->send_message) return NULL;
    b = (FlatTunnelTcpBridge *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->callbacks = *callbacks; b->context = callback_context;
    b->forward_window_bytes = config->forward.window_bytes;
    memset(&fc, 0, sizeof fc);
    fc.send_data = forward_send_data; fc.send_shutdown_write = forward_send_shutdown;
    fc.send_window_update = forward_send_window_update;
    fc.on_event = forward_event;
    b->forward = flat_tunnel_tcp_forward_create(&config->forward, &fc, b);
    memset(&oc, 0, sizeof oc);
    oc.on_result = open_result; oc.on_channel_close = open_channel_close;
    b->open = flat_tunnel_tcp_open_create(policy, &config->open, &oc, b);
    if (config->listener.max_listeners) {
        FlatTunnelTcpListenerCallbacks lc;
        memset(&lc, 0, sizeof lc);
        lc.on_accepted = listener_accepted;
        lc.on_listen_result = listener_result;
        lc.on_listener_stopped = listener_stopped;
        b->listener = flat_tunnel_tcp_listener_create(&config->listener, &lc, b);
    }
    if (config->udp.max_sockets) {
        FlatTunnelUdpBridgeCallbacks uc;
        memset(&uc, 0, sizeof uc);
        uc.send_message = udp_send_message;
        uc.on_channel_event = udp_channel_event;
        b->udp = flat_tunnel_udp_bridge_create(policy, &config->udp, &uc, b);
    }
    if (!b->forward || !b->open || (config->listener.max_listeners && !b->listener) ||
        (config->udp.max_sockets && !b->udp)) {
        flat_tunnel_udp_bridge_destroy(b->udp);
        flat_tunnel_tcp_listener_destroy(b->listener);
        flat_tunnel_tcp_forward_destroy(b->forward);
        flat_tunnel_tcp_open_destroy(b->open);
        free(b); return NULL;
    }
    return b;
}

int flat_tunnel_tcp_bridge_message(FlatTunnelTcpBridge *b, uint64_t peer,
                                   const FlatTunnelMessage *m) {
    int rc;
    if (!b || !peer || !m) return -1;
    switch (m->type) {
        case FLAT_TUNNEL_UDP_BIND:
        case FLAT_TUNNEL_UDP_DATAGRAM:
        case FLAT_TUNNEL_UDP_CLOSE:
            return b->udp ? flat_tunnel_udp_bridge_message(b->udp, peer, m) : -1;
        case FLAT_TUNNEL_TCP_LISTEN:
        case FLAT_TUNNEL_TCP_STOP_LISTENER:
            return b->listener ? flat_tunnel_tcp_listener_message(b->listener, peer, m) : -1;
        case FLAT_TUNNEL_TCP_OPEN:
            rc = flat_tunnel_tcp_open_submit(b->open, peer, m);
            if (rc == 0) return 0;
            if (rc == 1) return -1;
            (void)send_control(b, peer, m->channel_id, FLAT_TUNNEL_TCP_OPENED, 1, 0,
                rc == 2 ? "TCP channel capacity exhausted" : "TCP destination denied or invalid");
            return 0;
        case FLAT_TUNNEL_TCP_DATA:
            rc = flat_tunnel_tcp_forward_peer_data(b->forward, peer, m->channel_id,
                                                   m->data, m->data_length);
            return rc == 1 ? -2 : rc;
        case FLAT_TUNNEL_TCP_SHUTDOWN_WRITE:
            return flat_tunnel_tcp_forward_peer_shutdown_write(b->forward, peer, m->channel_id);
        case FLAT_TUNNEL_WINDOW_UPDATE:
            return flat_tunnel_tcp_forward_add_peer_credit(b->forward, peer, m->channel_id, m->credit);
        case FLAT_TUNNEL_TCP_CLOSE:
            b->suppress_close_peer = peer; b->suppress_close_channel = m->channel_id;
            flat_tunnel_tcp_open_close_channel(b->open, peer, m->channel_id);
            flat_tunnel_tcp_forward_close(b->forward, peer, m->channel_id);
            b->suppress_close_peer = 0; b->suppress_close_channel = 0;
            return 0;
        default: return 1;
    }
}

size_t flat_tunnel_tcp_bridge_poll(FlatTunnelTcpBridge *b) {
    size_t n;
    if (!b) return 0;
    n = flat_tunnel_tcp_open_poll(b->open, 0);
    if (b->listener) n += flat_tunnel_tcp_listener_poll(b->listener);
    if (b->udp) n += flat_tunnel_udp_bridge_poll(b->udp);
    n += flat_tunnel_tcp_forward_poll(b->forward);
    return n;
}
void flat_tunnel_tcp_bridge_peer_closed(FlatTunnelTcpBridge *b, uint64_t peer) {
    if (!b || !peer) return;
    b->suppress_all_peer_close = peer;
    if (b->listener) flat_tunnel_tcp_listener_peer_closed(b->listener, peer);
    if (b->udp) flat_tunnel_udp_bridge_peer_closed(b->udp, peer);
    flat_tunnel_tcp_open_peer_closed(b->open, peer);
    flat_tunnel_tcp_forward_peer_closed(b->forward, peer);
    b->suppress_all_peer_close = 0;
}
size_t flat_tunnel_tcp_bridge_channels(const FlatTunnelTcpBridge *b) {
    return b ? flat_tunnel_tcp_open_channels(b->open) +
        flat_tunnel_tcp_listener_accepted_count(b->listener) : 0;
}
size_t flat_tunnel_tcp_bridge_buffered(const FlatTunnelTcpBridge *b) {
    return b ? flat_tunnel_tcp_forward_buffered(b->forward) : 0;
}
size_t flat_tunnel_tcp_bridge_udp_sockets(const FlatTunnelTcpBridge *b) {
    return b ? flat_tunnel_udp_bridge_sockets(b->udp) : 0;
}
size_t flat_tunnel_tcp_bridge_udp_pending_bytes(const FlatTunnelTcpBridge *b) {
    return b ? flat_tunnel_udp_bridge_pending_bytes(b->udp) : 0;
}
void flat_tunnel_tcp_bridge_destroy(FlatTunnelTcpBridge *b) {
    if (!b) return;
    flat_tunnel_udp_bridge_destroy(b->udp);
    flat_tunnel_tcp_listener_destroy(b->listener);
    flat_tunnel_tcp_open_destroy(b->open);
    flat_tunnel_tcp_forward_destroy(b->forward);
    free(b);
}
