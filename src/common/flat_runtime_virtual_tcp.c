#include "flat_runtime_virtual_tcp.h"
#include "flat_runtime_socket_event.h"
#include "flat_runtime_tcp.h" /* shared runtime socket source-ID allocator */
#include "flat_value.h"

#include <stdlib.h>
#include <string.h>

#define VIRTUAL_TCP_EVENT_CHUNK 16384u

typedef struct VirtualTcpListener {
    uint64_t id, source_id;
    uint16_t port;
    char host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    struct VirtualTcpListener *next;
} VirtualTcpListener;

typedef struct VirtualTcpPeer {
    uint64_t id, source_id;
    int paused, eof_published, closing;
    int remote, connecting;
    struct VirtualTcpPeer *next;
} VirtualTcpPeer;

struct FlatRuntimeVirtualTcp {
    FlatRuntime *runtime;
    FlatVirtualNet *network;
    VirtualTcpListener *listeners;
    VirtualTcpPeer *peers;
    int destroying;
    uint64_t next_remote_id;
    FlatRuntimeVirtualTcpRemoteOps remote_ops;
    void *remote_context;
};

static VirtualTcpListener *vtcp_find_listener(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpListener *item;
    for (item = tcp ? tcp->listeners : NULL; item; item = item->next)
        if (item->id == id) return item;
    return NULL;
}
static VirtualTcpPeer *vtcp_find_peer(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpPeer *item;
    for (item = tcp ? tcp->peers : NULL; item; item = item->next)
        if (item->id == id) return item;
    return NULL;
}
static void vtcp_remove_peer(FlatRuntimeVirtualTcp *tcp, VirtualTcpPeer *peer) {
    VirtualTcpPeer **link;
    for (link = &tcp->peers; *link; link = &(*link)->next) {
        if (*link == peer) { *link = peer->next; free(peer); return; }
    }
}
static int vtcp_publish_object(FlatRuntimeVirtualTcp *tcp, uint64_t source_id,
                               FlatSocketEvent event,
                               const char *const *names, FlatValue *values, size_t count) {
    char (*keys)[FLAT_OBJ_KEY_MAX + 1] = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload;
    uint32_t object_id = 0;
    size_t i;
    int rc = -1;
    memset(&payload, 0, sizeof payload);
    if (!tcp || !source_id || !names || !values || !count) return -1;
    keys = (char (*)[FLAT_OBJ_KEY_MAX + 1])calloc(count, sizeof *keys);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!keys || !coll || !pool) goto done;
    for (i = 0; i < count; ++i) {
        size_t n = strlen(names[i]);
        if (n > FLAT_OBJ_KEY_MAX) goto done;
        memcpy(keys[i], names[i], n + 1u);
    }
    if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, (int)count, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(tcp->runtime, source_id, event,
                                            &payload, coll, pool, NULL);
done:
    if (coll) { flat_value_release(coll, pool, &payload); flat_coll_destroy(coll); }
    if (pool) flat_pool_destroy(pool);
    free(keys);
    return rc;
}
static int vtcp_publish_simple(FlatRuntimeVirtualTcp *tcp, uint64_t source_id,
                               FlatSocketEvent event) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_value_set_null(&value) == 0)
        rc = flat_runtime_socket_event_publish(tcp->runtime, source_id, event,
                                                &value, coll, pool, NULL);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
static int vtcp_publish_error(FlatRuntimeVirtualTcp *tcp, uint64_t source_id,
                              const char *operation, const char *category,
                              const char *message) {
    static const char *names[] = {"transport", "operation", "category", "message"};
    FlatValue values[4];
    memset(values, 0, sizeof values);
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        flat_value_set_str_inline(&values[1], operation, strlen(operation)) != 0 ||
        flat_value_set_str_inline(&values[2], category, strlen(category)) != 0 ||
        flat_value_set_str_inline(&values[3], message, strlen(message)) != 0) return -1;
    return vtcp_publish_object(tcp, source_id, FLAT_SOCKET_EVENT_ERROR, names, values, 4);
}
static int vtcp_publish_receive(FlatRuntimeVirtualTcp *tcp, uint64_t source_id,
                                const void *data, size_t length, int eof) {
    static const char *names[] = {"transport", "data", "eof"};
    FlatValue values[3];
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload;
    uint32_t object_id = 0, data_id = 0;
    char keys[3][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    size_t i;
    int rc = -1;
    memset(values, 0, sizeof values); memset(&payload, 0, sizeof payload);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!coll || !pool) goto done;
    for (i = 0; i < 3; ++i) memcpy(keys[i], names[i], strlen(names[i]) + 1u);
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        (length && (flat_pool_alloc_copy(pool, data, length, &data_id) != 0 ||
                    flat_value_set_str_ref(&values[1], data_id) != 0)) ||
        (!length && flat_value_set_str_inline(&values[1], "", 0) != 0) ||
        flat_value_set_bool(&values[2], eof) != 0) goto done;
    if (length) flat_value_retain(coll, pool, &values[1]);
    if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, 3, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(tcp->runtime, source_id,
            FLAT_SOCKET_EVENT_RECEIVE, &payload, coll, pool, NULL);
done:
    if (coll) {
        flat_value_release(coll, pool, &payload);
        flat_value_release(coll, pool, &values[1]);
        flat_coll_destroy(coll);
    }
    if (pool) flat_pool_destroy(pool);
    return rc;
}
static int vtcp_publish_connection(FlatRuntimeVirtualTcp *tcp,
                                   uint64_t listener_source, uint64_t listener_id,
                                   uint64_t peer_id, uint64_t peer_source,
                                   const char *remote_host, uint16_t remote_port,
                                   const char *local_host, uint16_t local_port) {
    static const char *names[] = {"transport", "listenerId", "socketId", "sourceId",
                                  "remoteAddress", "remotePort", "localAddress", "localPort"};
    FlatValue values[8];
    memset(values, 0, sizeof values);
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        flat_value_set_number(&values[1], (double)listener_id) != 0 ||
        flat_value_set_number(&values[2], (double)peer_id) != 0 ||
        flat_value_set_number(&values[3], (double)peer_source) != 0 ||
        flat_value_set_str_inline(&values[4], remote_host, strlen(remote_host)) != 0 ||
        flat_value_set_number(&values[5], remote_port) != 0 ||
        flat_value_set_str_inline(&values[6], local_host, strlen(local_host)) != 0 ||
        flat_value_set_number(&values[7], local_port) != 0) return -1;
    return vtcp_publish_object(tcp, listener_source, FLAT_SOCKET_EVENT_CONNECTION,
                                names, values, 8);
}
static void vtcp_peer_notify(void *user, uint64_t peer_id) {
    FlatRuntimeVirtualTcp *tcp = (FlatRuntimeVirtualTcp *)user;
    VirtualTcpPeer *peer;
    unsigned char buffer[VIRTUAL_TCP_EVENT_CHUNK];
    if (!tcp || tcp->destroying) return;
    peer = vtcp_find_peer(tcp, peer_id);
    if (!peer || peer->paused || peer->closing) return;
    for (;;) {
        size_t length = 0;
        int rc = flat_virtual_net_tcp_peek(tcp->network, peer_id, buffer,
                                           sizeof buffer, &length);
        if (rc == FLAT_VIRTUAL_NET_OK) {
            rc = vtcp_publish_receive(tcp, peer->source_id, buffer, length, 0);
            if (rc == -2) { peer->paused = 1; return; }
            if (rc < 0) {
                uint64_t source_id = peer->source_id;
                peer->closing = 1;
                (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, peer_id, NULL, NULL);
                (void)flat_virtual_net_tcp_close(tcp->network, peer_id);
                vtcp_remove_peer(tcp, peer);
                (void)vtcp_publish_error(tcp, source_id, "receive", "overflow",
                                         "virtual TCP receive event could not be queued");
                (void)vtcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                return;
            }
            if (flat_virtual_net_tcp_consume(tcp->network, peer_id, length) != FLAT_VIRTUAL_NET_OK) {
                uint64_t source_id = peer->source_id;
                peer->closing = 1;
                (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, peer_id, NULL, NULL);
                (void)flat_virtual_net_tcp_close(tcp->network, peer_id);
                vtcp_remove_peer(tcp, peer);
                (void)vtcp_publish_error(tcp, source_id, "receive", "io",
                                         "virtual TCP stream consume failed");
                (void)vtcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                return;
            }
            continue;
        }
        if ((rc == FLAT_VIRTUAL_NET_EOF || rc == FLAT_VIRTUAL_NET_CLOSED) &&
            !peer->eof_published) {
            rc = vtcp_publish_receive(tcp, peer->source_id, NULL, 0, 1);
            if (rc == -2) { peer->paused = 1; return; }
            if (rc < 0) {
                uint64_t source_id = peer->source_id;
                peer->closing = 1;
                (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, peer_id, NULL, NULL);
                (void)flat_virtual_net_tcp_close(tcp->network, peer_id);
                vtcp_remove_peer(tcp, peer);
                (void)vtcp_publish_error(tcp, source_id, "receive", "overflow",
                                         "virtual TCP EOF event could not be queued");
                (void)vtcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                return;
            }
            peer->eof_published = 1;
        }
        break;
    }
}
static void vtcp_listener_notify(void *user, uint64_t listener_id) {
    FlatRuntimeVirtualTcp *tcp = (FlatRuntimeVirtualTcp *)user;
    VirtualTcpListener *listener;
    if (!tcp || tcp->destroying) return;
    listener = vtcp_find_listener(tcp, listener_id);
    if (!listener) return;
    for (;;) {
        uint64_t peer_id = 0, source_id = 0;
        uint16_t local_port = 0, remote_port = 0;
        char local_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
        char remote_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
        VirtualTcpPeer *peer;
        int rc = flat_virtual_net_tcp_accept(tcp->network, listener_id, &peer_id,
                    local_host, sizeof local_host, &local_port,
                    remote_host, sizeof remote_host, &remote_port);
        if (rc == FLAT_VIRTUAL_NET_EMPTY) break;
        if (rc != FLAT_VIRTUAL_NET_OK) {
            (void)vtcp_publish_error(tcp, listener->source_id, "accept", "io",
                                     "virtual TCP accept failed");
            break;
        }
        peer = (VirtualTcpPeer *)calloc(1, sizeof *peer);
        if (!peer || flat_runtime_allocate_socket_source_id(tcp->runtime, &source_id) != 0) {
            free(peer);
            (void)flat_virtual_net_tcp_close(tcp->network, peer_id);
            (void)vtcp_publish_error(tcp, listener->source_id, "accept", "capacity",
                                     "unable to allocate virtual TCP peer");
            continue;
        }
        peer->id = peer_id; peer->source_id = source_id;
        peer->next = tcp->peers; tcp->peers = peer;
        if (flat_virtual_net_tcp_peer_set_notify(tcp->network, peer_id,
                                                  vtcp_peer_notify, tcp) != FLAT_VIRTUAL_NET_OK ||
            vtcp_publish_connection(tcp, listener->source_id, listener_id, peer_id,
                                    source_id, remote_host, remote_port,
                                    local_host, local_port) < 0 ||
            vtcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN) < 0) {
            peer->closing = 1;
            (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, peer_id, NULL, NULL);
            (void)flat_virtual_net_tcp_close(tcp->network, peer_id);
            vtcp_remove_peer(tcp, peer);
            (void)vtcp_publish_error(tcp, listener->source_id, "accept", "overflow",
                                     "virtual TCP connection event could not be queued");
        }
    }
}

FlatRuntimeVirtualTcp *flat_runtime_virtual_tcp_create(FlatRuntime *runtime,
                                                        FlatVirtualNet *network) {
    FlatRuntimeVirtualTcp *tcp;
    if (!runtime || !network) return NULL;
    tcp = (FlatRuntimeVirtualTcp *)calloc(1, sizeof *tcp);
    if (!tcp) return NULL;
    tcp->runtime = runtime; tcp->network = network;
    tcp->next_remote_id = UINT64_C(0x40000000);
    return tcp;
}
int flat_runtime_virtual_tcp_set_remote_ops(FlatRuntimeVirtualTcp *tcp,
        const FlatRuntimeVirtualTcpRemoteOps *ops, void *context) {
    if (!tcp || tcp->destroying) return -1;
    if (ops) tcp->remote_ops = *ops;
    else memset(&tcp->remote_ops, 0, sizeof tcp->remote_ops);
    tcp->remote_context = context;
    return 0;
}

int flat_runtime_virtual_tcp_remote_open(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpPeer *peer;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id)) || !peer->remote ||
        !peer->connecting || peer->closing) return -1;
    peer->connecting = 0;
    if (vtcp_publish_simple(tcp, peer->source_id, FLAT_SOCKET_EVENT_OPEN) < 0) {
        (void)flat_runtime_virtual_tcp_remote_fail(tcp, id, "connect", "overflow",
                "remote TCP open event could not be queued");
        return -1;
    }
    return 0;
}

int flat_runtime_virtual_tcp_remote_receive(FlatRuntimeVirtualTcp *tcp,
        uint64_t id, const void *data, size_t length, int eof) {
    VirtualTcpPeer *peer;
    int rc;
    if (!tcp || (!data && length) || !(peer = vtcp_find_peer(tcp, id)) ||
        !peer->remote || peer->connecting || peer->closing || peer->eof_published)
        return -1;
    if (peer->paused) return -2;
    rc = vtcp_publish_receive(tcp, peer->source_id, data, length, eof ? 1 : 0);
    if (rc == -2) { peer->paused = 1; return -2; }
    if (rc < 0) return -1;
    if (eof) peer->eof_published = 1;
    return 0;
}

int flat_runtime_virtual_tcp_remote_close(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpPeer *peer;
    uint64_t source;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id)) || !peer->remote) return -1;
    source = peer->source_id;
    peer->closing = 1;
    vtcp_remove_peer(tcp, peer);
    return vtcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
}
int flat_runtime_virtual_tcp_remote_fail(FlatRuntimeVirtualTcp *tcp,
        uint64_t id, const char *operation, const char *category,
        const char *message) {
    VirtualTcpPeer *peer;
    uint64_t source;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id)) || !peer->remote) return -1;
    source = peer->source_id;
    peer->closing = 1;
    if (tcp->remote_ops.close) (void)tcp->remote_ops.close(tcp->remote_context, id);
    vtcp_remove_peer(tcp, peer);
    (void)vtcp_publish_error(tcp, source, operation ? operation : "connect",
            category ? category : "remote", message ? message : "remote TCP connection failed");
    (void)vtcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
    return 0;
}
int flat_runtime_virtual_tcp_destroy(FlatRuntimeVirtualTcp *tcp) {
    VirtualTcpListener *listener;
    VirtualTcpPeer *peer;
    if (!tcp) return -1;
    tcp->destroying = 1;
    for (listener = tcp->listeners; listener; listener = listener->next) {
        (void)flat_virtual_net_tcp_listener_set_notify(tcp->network, listener->id, NULL, NULL);
        if (flat_virtual_net_tcp_listener_state(tcp->network, listener->id) == 1)
            (void)flat_virtual_net_tcp_stop(tcp->network, listener->id);
    }
    for (peer = tcp->peers; peer; peer = peer->next) {
        if (peer->remote) {
            if (tcp->remote_ops.close)
                (void)tcp->remote_ops.close(tcp->remote_context, peer->id);
        } else {
            (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, peer->id, NULL, NULL);
            (void)flat_virtual_net_tcp_close(tcp->network, peer->id);
        }
    }
    listener = tcp->listeners;
    while (listener) { VirtualTcpListener *next = listener->next; free(listener); listener = next; }
    peer = tcp->peers;
    while (peer) { VirtualTcpPeer *next = peer->next; free(peer); peer = next; }
    free(tcp);
    return 0;
}
int flat_runtime_virtual_tcp_listen(FlatRuntimeVirtualTcp *tcp, const char *host,
                                    uint16_t port, int backlog, uint64_t *out_id,
                                    uint64_t *out_source, uint16_t *out_port) {
    VirtualTcpListener *listener;
    uint64_t id = 0, source = 0;
    uint16_t bound = 0;
    int rc;
    if (out_id) *out_id = 0;
    if (out_source) *out_source = 0;
    if (out_port) *out_port = 0;
    if (!tcp || tcp->destroying || !host || !out_id || !out_source || !out_port ||
        backlog < 1 || backlog > 1024) return -1;
    listener = (VirtualTcpListener *)calloc(1, sizeof *listener);
    if (!listener) return -1;
    rc = flat_virtual_net_tcp_listen(tcp->network, host, port, (size_t)backlog, &id, &bound);
    if (rc != FLAT_VIRTUAL_NET_OK || flat_runtime_allocate_socket_source_id(tcp->runtime, &source) != 0) {
        if (rc == FLAT_VIRTUAL_NET_OK) (void)flat_virtual_net_tcp_stop(tcp->network, id);
        free(listener); return -1;
    }
    listener->id = id; listener->source_id = source; listener->port = bound;
    strncpy(listener->host, host, sizeof listener->host - 1u);
    listener->next = tcp->listeners; tcp->listeners = listener;
    if (flat_virtual_net_tcp_listener_set_notify(tcp->network, id,
                                                  vtcp_listener_notify, tcp) != FLAT_VIRTUAL_NET_OK) {
        tcp->listeners = listener->next;
        (void)flat_virtual_net_tcp_stop(tcp->network, id);
        free(listener); return -1;
    }
    *out_id = id; *out_source = source; *out_port = bound;
    return 0;
}
int flat_runtime_virtual_tcp_connect(FlatRuntimeVirtualTcp *tcp, const char *host,
                                     uint16_t port, uint32_t timeout_ms,
                                     uint64_t *out_id, uint64_t *out_source) {
    VirtualTcpPeer *peer;
    uint64_t id = 0, source = 0;
    uint16_t local_port = 0;
    int rc;
    /* Virtual connects are synchronous and never resolve DNS, but retain the
       public API's timeout argument validation. */
    if (out_id) *out_id = 0;
    if (out_source) *out_source = 0;
    if (!tcp || tcp->destroying || !host || !*host || !port || !out_id || !out_source ||
        timeout_ms < 1u || timeout_ms > 300000u) return -1;
    peer = (VirtualTcpPeer *)calloc(1, sizeof *peer);
    if (!peer) return -1;
    if (tcp->remote_ops.route) {
        int route = tcp->remote_ops.route(tcp->remote_context, host, port);
        if (route < 0) { free(peer); return -1; }
        if (route > 0) {
            if (!tcp->remote_ops.open || tcp->next_remote_id == UINT64_MAX ||
                flat_runtime_allocate_socket_source_id(tcp->runtime, &source) != 0) {
                free(peer); return -1;
            }
            id = tcp->next_remote_id++;
            peer->id = id; peer->source_id = source;
            peer->remote = 1; peer->connecting = 1;
            peer->next = tcp->peers; tcp->peers = peer;
            if (tcp->remote_ops.open(tcp->remote_context, id, host, port, timeout_ms) != 0) {
                vtcp_remove_peer(tcp, peer);
                return -1;
            }
            *out_id = id; *out_source = source;
            return 0;
        }
    }
    rc = flat_virtual_net_tcp_connect(tcp->network, "127.0.0.1", host, port, &id, &local_port);
    if (rc != FLAT_VIRTUAL_NET_OK || flat_runtime_allocate_socket_source_id(tcp->runtime, &source) != 0) {
        if (rc == FLAT_VIRTUAL_NET_OK) (void)flat_virtual_net_tcp_close(tcp->network, id);
        free(peer); return -1;
    }
    peer->id = id; peer->source_id = source;
    peer->next = tcp->peers; tcp->peers = peer;
    if (flat_virtual_net_tcp_peer_set_notify(tcp->network, id, vtcp_peer_notify, tcp) != FLAT_VIRTUAL_NET_OK ||
        vtcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_OPEN) < 0) {
        peer->closing = 1;
        (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, id, NULL, NULL);
        (void)flat_virtual_net_tcp_close(tcp->network, id);
        vtcp_remove_peer(tcp, peer);
        return -1;
    }
    *out_id = id; *out_source = source;
    return 0;
}
int flat_runtime_virtual_tcp_peer_source(FlatRuntimeVirtualTcp *tcp, uint64_t id, uint64_t *out) {
    VirtualTcpPeer *peer;
    if (out) *out = 0;
    if (!tcp || !out || !(peer = vtcp_find_peer(tcp, id))) return -1;
    *out = peer->source_id; return 0;
}
int flat_runtime_virtual_tcp_listener_source(FlatRuntimeVirtualTcp *tcp, uint64_t id, uint64_t *out) {
    VirtualTcpListener *listener;
    if (out) *out = 0;
    if (!tcp || !out || !(listener = vtcp_find_listener(tcp, id))) return -1;
    *out = listener->source_id; return 0;
}
int flat_runtime_virtual_tcp_listener_port(FlatRuntimeVirtualTcp *tcp, uint64_t id, uint16_t *out) {
    VirtualTcpListener *listener;
    if (out) *out = 0;
    if (!tcp || !out || !(listener = vtcp_find_listener(tcp, id))) return -1;
    *out = listener->port; return 0;
}
int flat_runtime_virtual_tcp_stop(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpListener *listener;
    if (!tcp || !(listener = vtcp_find_listener(tcp, id))) return -1;
    (void)flat_virtual_net_tcp_listener_set_notify(tcp->network, id, NULL, NULL);
    return flat_virtual_net_tcp_stop(tcp->network, id) == FLAT_VIRTUAL_NET_OK ? 0 : -1;
}
int flat_runtime_virtual_tcp_send(FlatRuntimeVirtualTcp *tcp, uint64_t id,
                                  const void *data, size_t length) {
    VirtualTcpPeer *peer;
    if (!tcp || tcp->destroying || (!data && length) || !(peer = vtcp_find_peer(tcp, id))) return -1;
    if (peer->remote) {
        /* A remote connect is asynchronous. A send attempted while the
         * TCP_OPEN is still pending is ordinary backpressure, not a fatal
         * socket error. This matches the public send contract (0 queued,
         * 1 temporarily unavailable, -1 fatal) and lets callers retry after
         * the socket 'open' event without triggering sockets.tcpSend.failed. */
        if (peer->connecting) return 1;
        if (peer->closing || !tcp->remote_ops.send) return -1;
        return tcp->remote_ops.send(tcp->remote_context, id, data, length);
    }
    { int rc = flat_virtual_net_tcp_send(tcp->network, id, data, length);
      return rc == FLAT_VIRTUAL_NET_OK ? 0 : rc == FLAT_VIRTUAL_NET_BACKPRESSURE ? 1 : -1; }
}
int flat_runtime_virtual_tcp_shutdown_write(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpPeer *peer;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id))) return -1;
    if (peer->remote)
        return !peer->connecting && !peer->closing && tcp->remote_ops.shutdown_write
            ? tcp->remote_ops.shutdown_write(tcp->remote_context, id) : -1;
    return flat_virtual_net_tcp_shutdown_write(tcp->network, id) == FLAT_VIRTUAL_NET_OK ? 0 : -1;
}
int flat_runtime_virtual_tcp_close(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    VirtualTcpPeer *peer;
    uint64_t source;
    int rc;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id))) return -1;
    peer->closing = 1; source = peer->source_id;
    if (peer->remote) {
        rc = tcp->remote_ops.close ? tcp->remote_ops.close(tcp->remote_context, id) : -1;
    } else {
        (void)flat_virtual_net_tcp_peer_set_notify(tcp->network, id, NULL, NULL);
        rc = flat_virtual_net_tcp_close(tcp->network, id) == FLAT_VIRTUAL_NET_OK ? 0 : -1;
    }
    vtcp_remove_peer(tcp, peer);
    (void)vtcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
    return rc == FLAT_VIRTUAL_NET_OK ? 0 : -1;
}
int flat_runtime_virtual_tcp_peer_state(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    int state;
    VirtualTcpPeer *peer;
    if (!tcp || !(peer = vtcp_find_peer(tcp, id))) return 0;
    if (peer->remote) return peer->connecting ? 3 : peer->eof_published ? 2 : 1;
    state = flat_virtual_net_tcp_peer_state(tcp->network, id);
    return state == 2 || state == 4 ? 2 : state == 3 || state == 1 ? 1 : 0;
}
int flat_runtime_virtual_tcp_listener_state(FlatRuntimeVirtualTcp *tcp, uint64_t id) {
    return tcp && vtcp_find_listener(tcp, id)
        ? flat_virtual_net_tcp_listener_state(tcp->network, id) : 0;
}
void flat_runtime_virtual_tcp_event_consumed(FlatRuntimeVirtualTcp *tcp, uint64_t source_id) {
    VirtualTcpPeer *peer;
    if (!tcp || !source_id || tcp->destroying) return;
    for (peer = tcp->peers; peer; peer = peer->next) {
        if (peer->source_id != source_id) continue;
        if (peer->remote) {
            uint64_t peer_id = peer->id;
            int was_paused = peer->paused;
            /* event_consumed may finish a pending remote close and remove the
             * peer. Re-find it before touching peer storage again. */
            if (tcp->remote_ops.event_consumed)
                tcp->remote_ops.event_consumed(tcp->remote_context, peer_id);
            peer = vtcp_find_peer(tcp, peer_id);
            if (peer && was_paused && peer->paused) {
                peer->paused = 0;
                if (tcp->remote_ops.resume)
                    tcp->remote_ops.resume(tcp->remote_context, peer_id);
            }
        } else if (peer->paused) {
            peer->paused = 0;
            vtcp_peer_notify(tcp, peer->id);
        }
        return;
    }
}
