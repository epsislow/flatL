#include "flat_runtime_udp.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_udp_transport.h"
#include "flat_io_service.h"
#include "flat_sync.h"
#include "flat_value.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

#define UDP_ID_MAX UINT64_C(9007199254740991)
#define UDP_DATAGRAM_MAX 65527u
#define UDP_BATCH_MAX 16u

typedef struct UdpSocket {
    uint64_t id, source_id;
    FlatUdpDescriptor descriptor;
    FlatTcpAddress local;
    unsigned char *pending;
    size_t pending_length;
    FlatTcpAddress pending_remote;
    int registered, paused, closed;
    struct UdpSocket *next;
} UdpSocket;

struct FlatRuntimeUdp {
    FlatRuntime *runtime;
    FlatMutex mutex;
    FlatIoService *service;
    UdpSocket *sockets;
    uint64_t next_id;
    int destroying, service_started;
};

static UdpSocket *udp_find(FlatRuntimeUdp *u, uint64_t id) {
    UdpSocket *s; for (s = u ? u->sockets : NULL; s; s = s->next) if (s->id == id) return s; return NULL;
}
static int udp_address_text(const FlatTcpAddress *a, char *out, size_t n) {
    const void *src;
    if (!a || !out || !n) return -1;
    src = a->address;
    if (!inet_ntop(a->family == 6 ? AF_INET6 : AF_INET, src, out, (socklen_t)n)) return -1;
    return 0;
}
static int udp_publish_receive(FlatRuntimeUdp *u, UdpSocket *s, const void *data,
                               size_t length, const FlatTcpAddress *remote) {
    char keys[6][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    static const char *names[] = {"transport", "data", "remoteAddress", "remotePort", "localAddress", "localPort"};
    char remote_text[64] = "", local_text[64] = "";
    FlatValue values[6], payload;
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    uint32_t object_id = 0, data_id = 0;
    int i, rc = -1;
    memset(values, 0, sizeof values); memset(&payload, 0, sizeof payload);
    if (!coll || !pool) goto done;
    for (i = 0; i < 6; ++i) memcpy(keys[i], names[i], strlen(names[i]) + 1);
    if (udp_address_text(remote, remote_text, sizeof remote_text) != 0 ||
        udp_address_text(&s->local, local_text, sizeof local_text) != 0 ||
        flat_value_set_str_inline(&values[0], "udp", 3) != 0 ||
        (length && flat_pool_alloc_copy(pool, data, length, &data_id) != 0) ||
        (length ? flat_value_set_str_ref(&values[1], data_id) : flat_value_set_str_inline(&values[1], "", 0)) != 0 ||
        flat_value_set_str_inline(&values[2], remote_text, strlen(remote_text)) != 0 ||
        flat_value_set_number(&values[3], remote->port) != 0 ||
        flat_value_set_str_inline(&values[4], local_text, strlen(local_text)) != 0 ||
        flat_value_set_number(&values[5], s->local.port) != 0) goto done;
    if (length) flat_value_retain(coll, pool, &values[1]);
    if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 6, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(u->runtime, s->source_id, FLAT_SOCKET_EVENT_RECEIVE,
                                           &payload, coll, pool, NULL);
done:
    if (coll) { flat_value_release(coll, pool, &payload); flat_value_release(coll, pool, &values[1]); flat_coll_destroy(coll); }
    if (pool) flat_pool_destroy(pool);
    return rc;
}
static int udp_publish_error(FlatRuntimeUdp *u, uint64_t source_id,
                             const char *operation, const char *category,
                             const char *message) {
    char keys[4][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    static const char *names[] = {"transport", "operation", "category", "message"};
    FlatValue values[4]; FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create(); uint32_t object_id = 0;
    int i, rc = -1; memset(values, 0, sizeof values);
    if (!coll || !pool) goto done;
    for (i = 0; i < 4; ++i) memcpy(keys[i], names[i], strlen(names[i]) + 1);
    if (flat_value_set_str_inline(&values[0], "udp", 3) != 0 ||
        flat_value_set_str_inline(&values[1], operation, strlen(operation)) != 0 ||
        flat_value_set_str_inline(&values[2], category, strlen(category)) != 0 ||
        flat_value_set_str_inline(&values[3], message, strlen(message)) != 0 ||
        flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 4, &object_id) != 0) goto done;
    { FlatValue payload; memset(&payload, 0, sizeof payload);
      if (flat_value_set_object(&payload, object_id) == 0) {
          flat_value_retain(coll, pool, &payload);
          rc = flat_runtime_socket_event_publish(u->runtime, source_id, FLAT_SOCKET_EVENT_ERROR,
                                                  &payload, coll, pool, NULL);
          flat_value_release(coll, pool, &payload);
      }
    }
done:
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static void udp_io_callback(void *context, const FlatIoEvent *event) {
    FlatRuntimeUdp *u = (FlatRuntimeUdp *)context;
    UdpSocket *s;
    unsigned count;
    unsigned char buffer[UDP_DATAGRAM_MAX];
    if (!u || !event || !event->token) return;
    flat_mutex_lock(&u->mutex);
    s = udp_find(u, event->token);
    if (!s || s->closed || u->destroying || s->paused) { flat_mutex_unlock(&u->mutex); return; }
    flat_mutex_unlock(&u->mutex);
    for (count = 0; count < UDP_BATCH_MAX; ++count) {
        FlatTcpAddress remote;
        long n;
        int rc;
        flat_mutex_lock(&u->mutex);
        s = udp_find(u, event->token);
        if (!s || s->closed || s->paused || u->destroying) { flat_mutex_unlock(&u->mutex); return; }
        n = flat_udp_socket_receive_from(s->descriptor, buffer, sizeof buffer, &remote);
        if (n == FLAT_UDP_IO_WOULD_BLOCK) { flat_mutex_unlock(&u->mutex); return; }
        if (n == FLAT_UDP_IO_TRUNCATED) {
            uint64_t source = s->source_id;
            flat_mutex_unlock(&u->mutex);
            /* Never publish partial datagram bytes as a complete message. */
            (void)udp_publish_error(u, source, "receive", "truncated",
                                    "UDP datagram exceeded the runtime receive limit and was discarded");
            continue;
        }
        if (n < 0) { flat_mutex_unlock(&u->mutex); return; }
        rc = udp_publish_receive(u, s, buffer, (size_t)n, &remote);
        if (rc == -2) {
            s->pending = (unsigned char *)malloc(n ? (size_t)n : 1);
            if (s->pending) { if (n) memcpy(s->pending, buffer, (size_t)n); s->pending_length = (size_t)n; s->pending_remote = remote; s->paused = 1; s->registered = 0; (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor); }
            else { uint64_t source = s->source_id; flat_mutex_unlock(&u->mutex); (void)udp_publish_error(u, source, "receive", "io", "UDP pending datagram allocation failed"); return; }
            flat_mutex_unlock(&u->mutex);
            return;
        }
        if (rc < 0) { uint64_t source = s->source_id; s->paused = 1; s->registered = 0; (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor); flat_mutex_unlock(&u->mutex); (void)udp_publish_error(u, source, "receive", rc == -3 ? "overflow" : "io", "UDP receive event could not be queued"); return; }
        flat_mutex_unlock(&u->mutex);
    }
}

FlatRuntimeUdp *flat_runtime_udp_create(FlatRuntime *runtime) {
    FlatRuntimeUdp *u;
    if (!runtime) return NULL;
    u = (FlatRuntimeUdp *)calloc(1, sizeof *u);
    if (!u) return NULL;
    if (flat_mutex_init(&u->mutex) != 0) { free(u); return NULL; }
    if (flat_udp_platform_init() != 0) { flat_mutex_destroy(&u->mutex); free(u); return NULL; }
    u->service = flat_io_service_create(udp_io_callback, u);
    if (!u->service) { flat_udp_platform_cleanup(); flat_mutex_destroy(&u->mutex); free(u); return NULL; }
    u->runtime = runtime; u->next_id = 1;
    return u;
}
int flat_runtime_udp_destroy(FlatRuntimeUdp *u) {
    UdpSocket *s;
    if (!u) return 0;
    flat_mutex_lock(&u->mutex); u->destroying = 1; flat_mutex_unlock(&u->mutex);
    if (u->service && flat_io_service_destroy(u->service) != 0) return -1;
    while ((s = u->sockets) != NULL) { u->sockets = s->next; if (s->descriptor != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(s->descriptor); free(s->pending); free(s); }
    (void)flat_udp_platform_cleanup(); flat_mutex_destroy(&u->mutex); free(u); return 0;
}

int flat_runtime_udp_bind(FlatRuntime *runtime, const char *host, uint16_t port,
                          uint64_t *out_id, uint64_t *out_source, uint16_t *out_port) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); FlatTcpAddress address, bound; UdpSocket *s; uint64_t source;
    if (out_id) *out_id = 0;
    if (out_source) *out_source = 0;
    if (out_port) *out_port = 0;
    if (!u || !out_id || !out_source || !out_port || flat_tcp_address_parse(host, port, &address) != 0) return -1;
    s = (UdpSocket *)calloc(1, sizeof *s); if (!s) return -1; s->descriptor = FLAT_UDP_INVALID_DESCRIPTOR;
    if (flat_udp_socket_bind(&address, &s->descriptor, &bound) != 0 || flat_runtime_allocate_socket_source_id(runtime, &source) != 0) { if (s->descriptor != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(s->descriptor); free(s); return -1; }
    flat_mutex_lock(&u->mutex);
    if (u->destroying || !u->next_id || u->next_id > UDP_ID_MAX) { flat_mutex_unlock(&u->mutex); flat_udp_socket_close(s->descriptor); free(s); return -1; }
    s->id = u->next_id++; s->source_id = source; s->local = bound;
    s->next = u->sockets; u->sockets = s;
    if (flat_io_service_add(u->service, (intptr_t)s->descriptor, FLAT_IO_EVENT_READ, s->id) != 0) { u->sockets = s->next; flat_mutex_unlock(&u->mutex); flat_udp_socket_close(s->descriptor); free(s); return -1; }
    s->registered = 1;
    if (!u->service_started) {
        if (flat_io_service_start(u->service) != 0) {
            (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor);
            u->sockets = s->next; flat_mutex_unlock(&u->mutex);
            flat_udp_socket_close(s->descriptor); free(s); return -1;
        }
        u->service_started = 1;
    }
    flat_mutex_unlock(&u->mutex);
    *out_id = s->id; *out_source = source; *out_port = bound.port; return 0;
}
int flat_runtime_udp_source(FlatRuntime *runtime, uint64_t id, uint64_t *out_source) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket *s;
    if (out_source) *out_source = 0;
    if (!u || !id || !out_source) return -1;
    flat_mutex_lock(&u->mutex); s = udp_find(u, id);
    if (s && !s->closed) *out_source = s->source_id;
    flat_mutex_unlock(&u->mutex); return *out_source ? 0 : -1;
}
int flat_runtime_udp_bound_port(FlatRuntime *runtime, uint64_t id, uint16_t *out_port) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket *s;
    if (out_port) *out_port = 0;
    if (!u || !id || !out_port) return -1;
    flat_mutex_lock(&u->mutex); s = udp_find(u, id);
    if (s && !s->closed) *out_port = s->local.port;
    flat_mutex_unlock(&u->mutex); return *out_port ? 0 : -1;
}
int flat_runtime_udp_send_to(FlatRuntime *runtime, uint64_t id, const char *host, uint16_t port, const void *data, size_t length) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket *s; FlatTcpAddress destination; long n;
    if (!u || !id || (!data && length) || length > UDP_DATAGRAM_MAX || flat_tcp_address_parse(host, port, &destination) != 0) return -1;
    flat_mutex_lock(&u->mutex); s = udp_find(u, id);
    if (!s || s->closed || u->destroying) { flat_mutex_unlock(&u->mutex); return -1; }
    n = flat_udp_socket_send_to(s->descriptor, &destination, data, length);
    flat_mutex_unlock(&u->mutex);
    return n == (long)length ? 0 : (n == FLAT_UDP_IO_WOULD_BLOCK ? 1 : -1);
}
int flat_runtime_udp_close(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket **link, *s; uint64_t source;
    if (!u || !id) return -1;
    flat_mutex_lock(&u->mutex);
    for (link = &u->sockets; *link && (*link)->id != id; link = &(*link)->next) {}
    s = *link; if (!s) { flat_mutex_unlock(&u->mutex); return -1; }
    *link = s->next; source = s->source_id; s->closed = 1;
    if (s->registered) (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor);
    flat_mutex_unlock(&u->mutex);
    flat_udp_socket_close(s->descriptor); free(s->pending); free(s);
    { FlatCollectionPool *c = flat_coll_create(); FlatStringPool *p = flat_pool_create(); FlatValue v; int rc = -1; memset(&v, 0, sizeof v); if (c && p && flat_value_set_null(&v) == 0) rc = flat_runtime_socket_event_publish(runtime, source, FLAT_SOCKET_EVENT_CLOSE, &v, c, p, NULL); if (c) flat_coll_destroy(c); if (p) flat_pool_destroy(p); return rc < 0 ? -1 : 0; }
}
int flat_runtime_udp_state(FlatRuntime *runtime, uint64_t id) { FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket *s; int rc; if (!u) return -1; flat_mutex_lock(&u->mutex); s = udp_find(u, id); rc = s && !s->closed ? 1 : 0; flat_mutex_unlock(&u->mutex); return rc; }
void flat_runtime_udp_event_consumed(FlatRuntimeUdp *u, uint64_t source) {
    UdpSocket *s; int rc;
    if (!u || !source) return;
    flat_mutex_lock(&u->mutex);
    for (s = u->sockets; s && s->source_id != source; s = s->next) {}
    if (!s || !s->paused || !s->pending || u->destroying) { flat_mutex_unlock(&u->mutex); return; }
    rc = udp_publish_receive(u, s, s->pending, s->pending_length, &s->pending_remote);
    if (rc == -2) { flat_mutex_unlock(&u->mutex); return; }
    free(s->pending); s->pending = NULL; s->pending_length = 0; s->paused = 0;
    if (rc >= 0 && flat_io_service_add(u->service, (intptr_t)s->descriptor, FLAT_IO_EVENT_READ, s->id) == 0) s->registered = 1;
    else { s->paused = 1; }
    flat_mutex_unlock(&u->mutex);
}
