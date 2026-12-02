#include "flat_runtime_virtual_udp.h"

#include "flat_runtime_socket_event.h"
#include "flat_runtime_tcp.h"
#include "flat_value.h"

#include <stdlib.h>
#include <string.h>

typedef struct FlatRuntimeVirtualUdpSocket {
    uint64_t id;
    uint64_t source_id;
    uint16_t port;
    char host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    int paused;
    int remote_used;
    struct FlatRuntimeVirtualUdpSocket *next;
} FlatRuntimeVirtualUdpSocket;

struct FlatRuntimeVirtualUdp {
    FlatRuntime *runtime;
    FlatVirtualNet *network;
    FlatRuntimeVirtualUdpSocket *sockets;
    int destroying;
    FlatRuntimeVirtualUdpRemoteOps remote_ops;
    void *remote_context;
};

static FlatRuntimeVirtualUdpSocket *virtual_udp_find(FlatRuntimeVirtualUdp *udp,
                                                      uint64_t id) {
    FlatRuntimeVirtualUdpSocket *socket;
    for (socket = udp ? udp->sockets : NULL; socket; socket = socket->next)
        if (socket->id == id) return socket;
    return NULL;
}

static int virtual_udp_publish_receive(FlatRuntimeVirtualUdp *udp,
                                       FlatRuntimeVirtualUdpSocket *socket,
                                       const void *data, size_t length,
                                       const char *remote_host,
                                       uint16_t remote_port) {
    static const char *names[] = {
        "transport", "data", "remoteAddress", "remotePort", "localAddress", "localPort"
    };
    char keys[6][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[6], payload;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint32_t object_id = 0, data_id = 0;
    size_t i;
    int rc = -1;
    memset(values, 0, sizeof values);
    memset(&payload, 0, sizeof payload);
    coll = flat_coll_create();
    pool = flat_pool_create();
    if (!coll || !pool) goto done;
    for (i = 0; i < 6; ++i) {
        size_t n = strlen(names[i]);
        if (n > FLAT_OBJ_KEY_MAX) goto done;
        memcpy(keys[i], names[i], n + 1u);
    }
    if (flat_value_set_str_inline(&values[0], "udp", 3) != 0 ||
        (length && flat_pool_alloc_copy(pool, data, length, &data_id) != 0) ||
        (length ? flat_value_set_str_ref(&values[1], data_id)
                : flat_value_set_str_inline(&values[1], "", 0)) != 0 ||
        flat_value_set_str_inline(&values[2], remote_host, strlen(remote_host)) != 0 ||
        flat_value_set_number(&values[3], remote_port) != 0 ||
        flat_value_set_str_inline(&values[4], socket->host, strlen(socket->host)) != 0 ||
        flat_value_set_number(&values[5], socket->port) != 0)
        goto done;
    if (length) flat_value_retain(coll, pool, &values[1]);
    if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, 6, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0)
        goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(udp->runtime, socket->source_id,
                                           FLAT_SOCKET_EVENT_RECEIVE,
                                           &payload, coll, pool, NULL);
done:
    if (coll) {
        flat_value_release(coll, pool, &payload);
        flat_value_release(coll, pool, &values[1]);
        flat_coll_destroy(coll);
    }
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static void virtual_udp_notify(void *user, uint64_t socket_id) {
    FlatRuntimeVirtualUdp *udp = (FlatRuntimeVirtualUdp *)user;
    FlatRuntimeVirtualUdpSocket *socket;
    unsigned char data[FLAT_VIRTUAL_NET_UDP_MAX_PAYLOAD];
    char remote_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    size_t length;
    uint16_t remote_port;
    int rc;
    if (!udp || udp->destroying) return;
    socket = virtual_udp_find(udp, socket_id);
    if (!socket || socket->paused) return;
    for (;;) {
        length = 0;
        remote_port = 0;
        remote_host[0] = '\0';
        rc = flat_virtual_net_udp_peek(udp->network, socket_id,
                                       data, sizeof data, &length,
                                       remote_host, sizeof remote_host,
                                       &remote_port);
        if (rc == FLAT_VIRTUAL_NET_EMPTY) break;
        if (rc != FLAT_VIRTUAL_NET_OK) continue;
        rc = virtual_udp_publish_receive(udp, socket, data, length,
                                         remote_host, remote_port);
        if (rc < 0) {
            socket->paused = 1;
            break;
        }
        if (flat_virtual_net_udp_consume(udp->network, socket_id) != FLAT_VIRTUAL_NET_OK) {
            socket->paused = 1;
            break;
        }
    }
}

int flat_runtime_virtual_udp_set_remote_ops(FlatRuntimeVirtualUdp *udp,
        const FlatRuntimeVirtualUdpRemoteOps *ops, void *context) {
    if (!udp || udp->destroying) return -1;
    if (ops) udp->remote_ops = *ops;
    else memset(&udp->remote_ops, 0, sizeof udp->remote_ops);
    udp->remote_context = context;
    return 0;
}

int flat_runtime_virtual_udp_remote_receive(FlatRuntimeVirtualUdp *udp,
        uint64_t id, const void *data, size_t length,
        const char *remote_host, uint16_t remote_port) {
    FlatRuntimeVirtualUdpSocket *socket;
    int rc;
    if (!udp || udp->destroying || (!data && length) || !remote_host ||
        !remote_port || !(socket = virtual_udp_find(udp, id))) return -1;
    if (socket->paused) return -2;
    rc = virtual_udp_publish_receive(udp, socket, data, length, remote_host, remote_port);
    if (rc == -2) socket->paused = 1;
    return rc;
}

FlatRuntimeVirtualUdp *flat_runtime_virtual_udp_create(FlatRuntime *runtime,
                                                        FlatVirtualNet *network) {
    FlatRuntimeVirtualUdp *udp;
    if (!runtime || !network) return NULL;
    udp = (FlatRuntimeVirtualUdp *)calloc(1, sizeof *udp);
    if (!udp) return NULL;
    udp->runtime = runtime;
    udp->network = network;
    return udp;
}

int flat_runtime_virtual_udp_destroy(FlatRuntimeVirtualUdp *udp) {
    FlatRuntimeVirtualUdpSocket *socket;
    if (!udp) return -1;
    udp->destroying = 1;
    socket = udp->sockets;
    while (socket) {
        FlatRuntimeVirtualUdpSocket *next = socket->next;
        (void)flat_virtual_net_udp_set_notify(udp->network, socket->id, NULL, NULL);
        if (socket->remote_used && udp->remote_ops.close)
            (void)udp->remote_ops.close(udp->remote_context, socket->id);
        (void)flat_virtual_net_udp_close(udp->network, socket->id);
        free(socket);
        socket = next;
    }
    free(udp);
    return 0;
}

int flat_runtime_virtual_udp_bind(FlatRuntimeVirtualUdp *udp, const char *host,
                                  uint16_t port, uint64_t *out_socket_id,
                                  uint64_t *out_source_id, uint16_t *out_bound_port) {
    FlatRuntimeVirtualUdpSocket *socket;
    uint64_t id = 0, source = 0;
    uint16_t bound = 0;
    int rc;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (out_bound_port) *out_bound_port = 0;
    if (!udp || udp->destroying || !host || !out_socket_id || !out_source_id ||
        !out_bound_port) return -1;
    socket = (FlatRuntimeVirtualUdpSocket *)calloc(1, sizeof *socket);
    if (!socket) return -1;
    rc = flat_virtual_net_udp_bind(udp->network, host, port, &id, &bound);
    if (rc != FLAT_VIRTUAL_NET_OK) { free(socket); return -1; }
    if (flat_runtime_allocate_socket_source_id(udp->runtime, &source) != 0) {
        (void)flat_virtual_net_udp_close(udp->network, id);
        free(socket);
        return -1;
    }
    socket->id = id;
    socket->source_id = source;
    socket->port = bound;
    strncpy(socket->host, host, sizeof socket->host - 1u);
    socket->host[sizeof socket->host - 1u] = '\0';
    socket->next = udp->sockets;
    udp->sockets = socket;
    if (flat_virtual_net_udp_set_notify(udp->network, id, virtual_udp_notify, udp) !=
        FLAT_VIRTUAL_NET_OK) {
        udp->sockets = socket->next;
        (void)flat_virtual_net_udp_close(udp->network, id);
        free(socket);
        return -1;
    }
    *out_socket_id = id;
    *out_source_id = source;
    *out_bound_port = bound;
    return 0;
}

int flat_runtime_virtual_udp_bound_port(FlatRuntimeVirtualUdp *udp, uint64_t id,
                                        uint16_t *out_bound_port) {
    FlatRuntimeVirtualUdpSocket *socket;
    if (out_bound_port) *out_bound_port = 0;
    if (!udp || !out_bound_port || !(socket = virtual_udp_find(udp, id))) return -1;
    *out_bound_port = socket->port;
    return 0;
}

int flat_runtime_virtual_udp_source(FlatRuntimeVirtualUdp *udp, uint64_t id,
                                    uint64_t *out_source_id) {
    FlatRuntimeVirtualUdpSocket *socket;
    if (out_source_id) *out_source_id = 0;
    if (!udp || !out_source_id || !(socket = virtual_udp_find(udp, id))) return -1;
    *out_source_id = socket->source_id;
    return 0;
}

int flat_runtime_virtual_udp_send_to(FlatRuntimeVirtualUdp *udp, uint64_t id,
                                     const char *host, uint16_t port,
                                     const void *data, size_t length) {
    FlatRuntimeVirtualUdpSocket *socket;
    int route;
    if (!udp || udp->destroying || !(socket = virtual_udp_find(udp, id)) ||
        !host || !port || (length && !data)) return -1;
    route = udp->remote_ops.route ?
        udp->remote_ops.route(udp->remote_context, host, port) : 0;
    if (route < 0) return -1;
    if (route > 0) {
        if (!udp->remote_ops.send_to) return -1;
        socket->remote_used = 1;
        return udp->remote_ops.send_to(udp->remote_context, id, host, port, data, length);
    }
    return flat_virtual_net_udp_send_to(udp->network, id, host, port, data, length);
}

int flat_runtime_virtual_udp_close(FlatRuntimeVirtualUdp *udp, uint64_t id) {
    FlatRuntimeVirtualUdpSocket **link, *socket;
    FlatCollectionPool *coll;
    FlatStringPool *pool;
    FlatValue value;
    int rc;
    if (!udp || !id) return -1;
    for (link = &udp->sockets; *link && (*link)->id != id; link = &(*link)->next) {}
    socket = *link;
    if (!socket) return -1;
    *link = socket->next;
    (void)flat_virtual_net_udp_set_notify(udp->network, id, NULL, NULL);
    if (socket->remote_used && udp->remote_ops.close)
        (void)udp->remote_ops.close(udp->remote_context, id);
    rc = flat_virtual_net_udp_close(udp->network, id);
    coll = flat_coll_create();
    pool = flat_pool_create();
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_value_set_null(&value) == 0)
        (void)flat_runtime_socket_event_publish(udp->runtime, socket->source_id,
                                                FLAT_SOCKET_EVENT_CLOSE,
                                                &value, coll, pool, NULL);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    free(socket);
    return rc == FLAT_VIRTUAL_NET_OK ? 0 : -1;
}

int flat_runtime_virtual_udp_state(FlatRuntimeVirtualUdp *udp, uint64_t id) {
    return udp && !udp->destroying && virtual_udp_find(udp, id) ? 1 : 0;
}

void flat_runtime_virtual_udp_event_consumed(FlatRuntimeVirtualUdp *udp,
                                             uint64_t source_id) {
    FlatRuntimeVirtualUdpSocket *socket;
    if (!udp || !source_id || udp->destroying) return;
    for (socket = udp->sockets; socket; socket = socket->next) {
        if (socket->source_id != source_id) continue;
        socket->paused = 0;
        if (udp->remote_ops.event_consumed)
            udp->remote_ops.event_consumed(udp->remote_context, socket->id);
        virtual_udp_notify(udp, socket->id);
        return;
    }
}
