#include "flat_tunnel_ws_relay.h"
#include "flat_ws_server_transport.h"
#include "flat_tunnel_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RELAY_DEFAULT_BACKLOG 32
#define RELAY_DEFAULT_PEERS 64
#define RELAY_DEFAULT_PENDING 16
#define RELAY_DEFAULT_FRAME (1024u * 1024u)

typedef struct RelayPeerSlot {
    FlatTunnelWsRelay *relay;
    uint64_t id;
    intptr_t descriptor;
    FlatWsServerUpgrade *upgrade;
    FlatTunnelWsGateway *gateway;
    FlatWsServerFrameReader *reader;
    unsigned char rx_buffer[16384];
    size_t rx_offset;
    size_t rx_length;
    int used;
    int pending_upgrade;
} RelayPeerSlot;

struct FlatTunnelWsRelay {
    FlatWsServerListener *listener;
    RelayPeerSlot *slots;
    size_t capacity;
    size_t max_peers;
    size_t max_pending;
    size_t max_frame;
    size_t active;
    size_t pending;
    size_t rejected;
    uint64_t next_id;
    FlatTunnelWsRelayCallbacks callbacks;
    void *callback_context;
    int stopped;
};

static void relay_error(char *dst, size_t cap, const char *message) {
    if (dst && cap) snprintf(dst, cap, "%s", message ? message : "tunnel relay error");
}

static RelayPeerSlot *find_slot(FlatTunnelWsRelay *relay, uint64_t id) {
    size_t i;
    if (!relay || !id) return NULL;
    for (i = 0; i < relay->capacity; ++i)
        if (relay->slots[i].used && relay->slots[i].id == id) return &relay->slots[i];
    return NULL;
}

static RelayPeerSlot *free_slot(FlatTunnelWsRelay *relay) {
    size_t i;
    for (i = 0; i < relay->capacity; ++i)
        if (!relay->slots[i].used) return &relay->slots[i];
    return NULL;
}

static int relay_peer_send_binary(void *context, const unsigned char *data, size_t length) {
    RelayPeerSlot *slot = (RelayPeerSlot *)context;
    char error[192];
    int rc;
    if (!slot || !slot->used || slot->descriptor < 0 || (!data && length)) return -1;
    /* The current native send primitive is synchronous. Temporarily restore
     * blocking mode for its complete write, then return to incremental reads. */
    if (flat_ws_server_peer_set_nonblocking(slot->descriptor, 0) != 0) return -1;
    rc = flat_ws_server_peer_send(slot->descriptor, FLAT_WS_SERVER_BINARY,
                                  data, (unsigned long)length, error, sizeof error);
    if (flat_ws_server_peer_set_nonblocking(slot->descriptor, 1) != 0) return -1;
    return rc;
}

static void relay_peer_close_transport(void *context) {
    RelayPeerSlot *slot = (RelayPeerSlot *)context;
    if (!slot || slot->descriptor < 0) return;
    flat_ws_server_peer_close(slot->descriptor);
    slot->descriptor = (intptr_t)-1;
}

static void relay_peer_message(void *context, const FlatTunnelMessage *message) {
    RelayPeerSlot *slot = (RelayPeerSlot *)context;
    /* Slot IDs are immutable while a callback is executing. */
    if (slot && slot->used && slot->gateway) {
        FlatTunnelWsRelay *relay = slot->relay;
        if (relay->callbacks.on_peer_message)
            relay->callbacks.on_peer_message(relay->callback_context, slot->id, message);
    }
}

static void relay_peer_error(void *context, int code, const char *message) {
    RelayPeerSlot *slot = (RelayPeerSlot *)context;
    if (slot && slot->used) {
        FlatTunnelWsRelay *relay = slot->relay;
        if (relay->callbacks.on_peer_error)
            relay->callbacks.on_peer_error(relay->callback_context, slot->id, code, message);
    }
}

static int relay_verify_auth(const unsigned char *token, size_t length, void *context) {
    RelayPeerSlot *slot = (RelayPeerSlot *)context;
    FlatTunnelWsRelay *relay = slot->relay;
    return relay->callbacks.verify_auth(token, length, relay->callback_context);
}

/* Each slot keeps a stable back-reference to its owning relay. */
static void slot_set_relay(FlatTunnelWsRelay *relay, RelayPeerSlot *slot) {
    slot->relay = relay;
}

static void slot_release(FlatTunnelWsRelay *relay, RelayPeerSlot *slot, int notify) {
    uint64_t id;
    int was_active_peer;
    if (!relay || !slot || !slot->used) return;
    id = slot->id;
    was_active_peer = slot->gateway != NULL;
    if (slot->upgrade) {
        flat_ws_server_upgrade_destroy(slot->upgrade);
        slot->upgrade = NULL;
    }
    if (slot->gateway) {
        flat_tunnel_ws_gateway_transport_closed(slot->gateway);
        flat_tunnel_ws_gateway_destroy(slot->gateway);
        slot->gateway = NULL;
        if (relay->active) relay->active--;
    }
    if (slot->reader) {
        flat_ws_server_frame_reader_destroy(slot->reader);
        slot->reader = NULL;
    }
    if (slot->descriptor >= 0) flat_ws_server_peer_close(slot->descriptor);
    if (slot->pending_upgrade && relay->pending) relay->pending--;
    memset(slot, 0, sizeof *slot);
    slot->relay = relay;
    slot->descriptor = (intptr_t)-1;
    if (notify && was_active_peer && relay->callbacks.on_peer_close)
        relay->callbacks.on_peer_close(relay->callback_context, id);
}

static int accept_one(FlatTunnelWsRelay *relay, long timeout_ms, char *error, size_t error_capacity) {
    intptr_t descriptor = (intptr_t)-1;
    RelayPeerSlot *slot;
    int rc;
    if (relay->active + relay->pending >= relay->max_peers + relay->max_pending)
        return 1;
    rc = flat_ws_server_listener_accept(relay->listener, timeout_ms, &descriptor,
                                        error, (unsigned long)error_capacity);
    if (rc == 1) return 1;
    if (rc != 0) return -1;
    if (relay->pending >= relay->max_pending || relay->active >= relay->max_peers) {
        relay->rejected++;
        flat_ws_server_peer_close(descriptor);
        return 0;
    }
    slot = free_slot(relay);
    if (!slot) {
        relay->rejected++;
        flat_ws_server_peer_close(descriptor);
        return 0;
    }
    memset(slot, 0, sizeof *slot);
    slot->relay = relay;
    slot->descriptor = descriptor;
    slot->id = ++relay->next_id;
    if (!slot->id) slot->id = ++relay->next_id;
    slot->used = 1;
    slot_set_relay(relay, slot);
    slot->upgrade = flat_ws_server_upgrade_begin(descriptor, error,
                                                  (unsigned long)error_capacity);
    if (!slot->upgrade) {
        relay->rejected++;
        slot_release(relay, slot, 0);
        return 0;
    }
    relay->pending++;
    slot->pending_upgrade = 1;
    return 0;
}

static int advance_upgrades(FlatTunnelWsRelay *relay, char *error, size_t error_capacity) {
    size_t i;
    int did_work = 0;
    for (i = 0; i < relay->capacity; ++i) {
        RelayPeerSlot *slot = &relay->slots[i];
        FlatTunnelWsGatewayCallbacks callbacks;
        int rc;
        if (!slot->used || !slot->upgrade) continue;
        rc = flat_ws_server_upgrade_step(slot->upgrade, error,
                                         (unsigned long)error_capacity);
        if (rc == 0) continue;
        flat_ws_server_upgrade_destroy(slot->upgrade);
        slot->upgrade = NULL;
        if (slot->pending_upgrade && relay->pending) relay->pending--;
        slot->pending_upgrade = 0;
        if (rc < 0) {
            relay->rejected++;
            slot_release(relay, slot, 0);
            did_work = 1;
            continue;
        }
        memset(&callbacks, 0, sizeof callbacks);
        callbacks.send_binary = relay_peer_send_binary;
        callbacks.close_transport = relay_peer_close_transport;
        callbacks.verify_auth = relay_verify_auth;
        callbacks.on_message = relay_peer_message;
        callbacks.on_error = relay_peer_error;
        if (flat_ws_server_peer_set_nonblocking(slot->descriptor, 1) != 0) {
            relay->rejected++;
            slot_release(relay, slot, 0);
            continue;
        }
        slot->reader = flat_ws_server_frame_reader_create((unsigned long)relay->max_frame);
        slot->gateway = flat_tunnel_ws_gateway_create(&callbacks, slot, relay->max_frame);
        if (!slot->reader || !slot->gateway) {
            relay->rejected++;
            slot_release(relay, slot, 0);
            continue;
        }
        relay->active++;
        if (relay->callbacks.on_peer_open)
            relay->callbacks.on_peer_open(relay->callback_context, slot->id);
        did_work = 1;
    }
    return did_work;
}

static void relay_notify_peer_error(RelayPeerSlot *slot, int code, const char *message) {
    FlatTunnelWsRelay *relay;
    if (!slot || !slot->used || !slot->relay) return;
    relay = slot->relay;
    if (relay->callbacks.on_peer_error)
        relay->callbacks.on_peer_error(relay->callback_context, slot->id, code, message);
}

static int poll_peer_slot(RelayPeerSlot *slot,
                          char *error, size_t error_capacity) {
    unsigned events = 0;
    int work = 0;
    if (!slot->used || !slot->gateway || slot->descriptor < 0) return 0;
    while (events < 8) {
        FlatWsServerFrameEvent event;
        size_t consumed = 0;
        int feed_rc;
        if (slot->rx_offset == slot->rx_length) {
            size_t received = 0;
            int read_rc = flat_ws_server_peer_recv_nonblocking(slot->descriptor,
                slot->rx_buffer, sizeof slot->rx_buffer, &received);
            if (read_rc == 0) break;
            if (read_rc < 0) {
                relay_error(error, error_capacity, "WebSocket peer closed or receive failed");
                relay_notify_peer_error(slot, -3, error && error_capacity ? error : "WebSocket peer receive failed");
                return -1;
            }
            slot->rx_offset = 0;
            slot->rx_length = received;
        }
        memset(&event, 0, sizeof event);
        feed_rc = flat_ws_server_frame_reader_feed(slot->reader,
            slot->rx_buffer + slot->rx_offset, slot->rx_length - slot->rx_offset,
            &consumed, &event, error, (unsigned long)error_capacity);
        slot->rx_offset += consumed;
        if (consumed) work = 1;
        if (feed_rc < 0) {
            flat_ws_server_frame_event_free(&event);
            relay_notify_peer_error(slot, -3, error && error_capacity ? error : "invalid WebSocket frame");
            return -1;
        }
        if (feed_rc == 0) {
            if (slot->rx_offset < slot->rx_length) {
                relay_error(error, error_capacity, "WebSocket frame parser made no progress");
                relay_notify_peer_error(slot, -3, error && error_capacity ? error : "WebSocket frame parser made no progress");
                return -1;
            }
            break;
        }
        work = 1;
        events++;
        if (event.opcode == FLAT_WS_SERVER_PING) {
            char send_error[192];
            if (flat_ws_server_peer_set_nonblocking(slot->descriptor, 0) != 0 ||
                flat_ws_server_peer_send(slot->descriptor, FLAT_WS_SERVER_PONG,
                    event.data, event.length, send_error, sizeof send_error) != 0 ||
                flat_ws_server_peer_set_nonblocking(slot->descriptor, 1) != 0) {
                flat_ws_server_frame_event_free(&event);
                relay_error(error, error_capacity, "unable to send WebSocket PONG");
                relay_notify_peer_error(slot, -3, error && error_capacity ? error : "unable to send WebSocket PONG");
                return -1;
            }
        } else if (event.opcode == FLAT_WS_SERVER_CLOSE) {
            char send_error[192];
            (void)flat_ws_server_peer_set_nonblocking(slot->descriptor, 0);
            (void)flat_ws_server_peer_send(slot->descriptor, FLAT_WS_SERVER_CLOSE,
                event.data, event.length, send_error, sizeof send_error);
            (void)flat_ws_server_peer_set_nonblocking(slot->descriptor, 1);
            flat_ws_server_frame_event_free(&event);
            return 2;
        } else if (event.opcode == FLAT_WS_SERVER_BINARY || event.opcode == FLAT_WS_SERVER_TEXT) {
            int gateway_rc = flat_tunnel_ws_gateway_receive(slot->gateway,
                (int)event.opcode, event.data, event.length);
            flat_ws_server_frame_event_free(&event);
            if (gateway_rc != 0) return -1;
            continue;
        }
        flat_ws_server_frame_event_free(&event);
        /* PONG is intentionally ignored by the gateway host. */
    }
    return work;
}

int flat_tunnel_ws_relay_start(const char *host, uint16_t port,
                               const FlatTunnelWsRelayConfig *config,
                               FlatTunnelWsRelay **out_relay,
                               uint16_t *out_bound_port,
                               char *error, size_t error_capacity) {
    FlatTunnelWsRelay *relay;
    size_t i;
    int backlog;
    if (out_relay) *out_relay = NULL;
    if (out_bound_port) *out_bound_port = 0;
    if (!host || !config || !out_relay || !out_bound_port ||
        !config->callbacks.verify_auth) {
        relay_error(error, error_capacity, "invalid tunnel relay arguments");
        return -1;
    }
    relay = (FlatTunnelWsRelay *)calloc(1, sizeof *relay);
    if (!relay) { relay_error(error, error_capacity, "out of memory"); return -1; }
    relay->max_peers = config->max_peers ? config->max_peers : RELAY_DEFAULT_PEERS;
    relay->max_pending = config->max_pending_upgrades ? config->max_pending_upgrades : RELAY_DEFAULT_PENDING;
    relay->max_frame = config->max_frame_bytes ? config->max_frame_bytes : RELAY_DEFAULT_FRAME;
    if (relay->max_peers > 4096 || relay->max_pending > 4096 ||
        relay->max_peers > SIZE_MAX - relay->max_pending ||
        relay->max_frame < FLAT_TUNNEL_HEADER_SIZE ||
        relay->max_frame > FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_MAX_PAYLOAD) {
        free(relay); relay_error(error, error_capacity, "relay peer limits exceed supported bounds"); return -1;
    }
    relay->capacity = relay->max_peers + relay->max_pending;
    relay->slots = (RelayPeerSlot *)calloc(relay->capacity, sizeof *relay->slots);
    if (!relay->slots) { free(relay); relay_error(error, error_capacity, "out of memory"); return -1; }
    for (i = 0; i < relay->capacity; ++i) {
        relay->slots[i].descriptor = (intptr_t)-1;
        slot_set_relay(relay, &relay->slots[i]);
    }
    relay->callbacks = config->callbacks;
    relay->callback_context = config->callback_context;
    relay->next_id = 0;
    backlog = config->backlog > 0 ? config->backlog : RELAY_DEFAULT_BACKLOG;
    if (flat_ws_server_listener_open(host, port, backlog, &relay->listener,
                                     out_bound_port, error,
                                     (unsigned long)error_capacity) != 0) {
        free(relay->slots);
        free(relay);
        return -1;
    }
    *out_relay = relay;
    if (error && error_capacity) error[0] = '\0';
    return 0;
}

int flat_tunnel_ws_relay_poll(FlatTunnelWsRelay *relay, long timeout_ms,
                              char *error, size_t error_capacity) {
    int accepted, upgraded, did_work = 0;
    size_t i;
    if (!relay || relay->stopped || timeout_ms < -1) {
        relay_error(error, error_capacity, "invalid or stopped tunnel relay");
        return -1;
    }
    /* Only block for listener readiness when there are no existing peers to service. */
    accepted = accept_one(relay,
        (relay->active == 0 && relay->pending == 0) ? timeout_ms : 0,
        error, error_capacity);
    if (accepted < 0) return -1;
    if (accepted == 0) did_work = 1;
    upgraded = advance_upgrades(relay, error, error_capacity);
    if (upgraded) did_work = 1;
    for (i = 0; i < relay->capacity; ++i) {
        RelayPeerSlot *slot = &relay->slots[i];
        int rc;
        if (!slot->used || !slot->gateway) continue;
        rc = poll_peer_slot(slot, error, error_capacity);
        if (rc == 0) continue;
        did_work = 1;
        if (rc == 2 || rc < 0) slot_release(relay, slot, 1);
    }
    return did_work ? 0 : 1;
}

int flat_tunnel_ws_relay_send(FlatTunnelWsRelay *relay, uint64_t peer_id,
                              const FlatTunnelMessage *message) {
    RelayPeerSlot *slot = find_slot(relay, peer_id);
    if (!slot || !slot->gateway || !message) return -1;
    return flat_tunnel_ws_gateway_send(slot->gateway, message);
}

int flat_tunnel_ws_relay_close_peer(FlatTunnelWsRelay *relay, uint64_t peer_id) {
    RelayPeerSlot *slot = find_slot(relay, peer_id);
    if (!slot) return -1;
    slot_release(relay, slot, 1);
    return 0;
}

void flat_tunnel_ws_relay_get_stats(const FlatTunnelWsRelay *relay,
                                    FlatTunnelWsRelayStats *out_stats) {
    if (!out_stats) return;
    memset(out_stats, 0, sizeof *out_stats);
    if (!relay) return;
    out_stats->active_peers = relay->active;
    out_stats->pending_upgrades = relay->pending;
    out_stats->rejected_connections = relay->rejected;
    out_stats->next_peer_id = relay->next_id;
}

void flat_tunnel_ws_relay_stop(FlatTunnelWsRelay *relay) {
    size_t i;
    if (!relay || relay->stopped) return;
    relay->stopped = 1;
    if (relay->listener) flat_ws_server_listener_shutdown(relay->listener);
    for (i = 0; i < relay->capacity; ++i)
        if (relay->slots[i].used) slot_release(relay, &relay->slots[i], 1);
    if (relay->listener) {
        flat_ws_server_listener_close(relay->listener);
        relay->listener = NULL;
    }
}

void flat_tunnel_ws_relay_destroy(FlatTunnelWsRelay *relay) {
    if (!relay) return;
    flat_tunnel_ws_relay_stop(relay);
    free(relay->slots);
    memset(relay, 0, sizeof *relay);
    free(relay);
}
