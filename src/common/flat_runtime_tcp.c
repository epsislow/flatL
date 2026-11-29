#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "flat_runtime_tcp.h"
#include "flat_runtime_event.h"
#include "flat_runtime_socket_event.h"
#include "flat_tcp_transport.h"
#include "flat_io_service.h"
#include "flat_sync.h"
#include "flat_value.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifndef _WIN32
#include <arpa/inet.h>
#endif

#define TCP_PEER_TOKEN (UINT64_C(1) << 63)
#define TCP_ID_MAX UINT64_C(9007199254740991)
#define TCP_ACCEPT_BATCH 32u
#define TCP_READ_CHUNK 16384u
#define TCP_PEER_QUEUE_MAX (1024u * 1024u)
#define TCP_RUNTIME_QUEUE_MAX (16u * 1024u * 1024u)

typedef struct TcpListener {
    uint64_t id, source_id;
    FlatTcpDescriptor descriptor;
    uint16_t bound_port;
    int active;
    struct TcpListener *next;
} TcpListener;

typedef struct TcpPeer {
    uint64_t id, source_id, listener_id;
    FlatTcpDescriptor descriptor;
    FlatTcpBuffer *output;
    size_t queued_bytes;
    int read_eof, write_closing, registered, closed;
    struct TcpPeer *next;
} TcpPeer;

struct FlatRuntimeTcp {
    FlatRuntime *runtime;
    FlatMutex mutex;
    FlatIoService *service;
    TcpListener *listeners;
    TcpPeer *peers;
    uint64_t next_id;
    size_t peer_count, queued_bytes;
    int service_started, destroying;
};

static TcpListener *tcp_find_listener(FlatRuntimeTcp *tcp, uint64_t id) {
    TcpListener *p; for (p = tcp ? tcp->listeners : NULL; p; p = p->next) if (p->id == id) return p; return NULL;
}
static TcpPeer *tcp_find_peer(FlatRuntimeTcp *tcp, uint64_t id) {
    TcpPeer *p; for (p = tcp ? tcp->peers : NULL; p; p = p->next) if (p->id == id) return p; return NULL;
}
static uint64_t tcp_next_id(FlatRuntimeTcp *tcp) {
    uint64_t id = tcp->next_id;
    if (!id || id > TCP_ID_MAX) return 0;
    tcp->next_id++;
    return id;
}

static int tcp_publish_object(FlatRuntimeTcp *tcp, uint64_t source_id,
                              FlatSocketEvent event,
                              const char (*keys)[FLAT_OBJ_KEY_MAX + 1],
                              FlatValue *values, int count) {
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload;
    uint32_t object_id = 0;
    int rc = -1;
    memset(&payload, 0, sizeof payload);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!coll || !pool) goto done;
    if (flat_obj_build(coll, pool, keys, values, count, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(tcp->runtime, source_id, event,
                                            &payload, coll, pool, NULL);
done:
    flat_value_release(coll, pool, &payload);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static int tcp_address_text(const FlatTcpAddress *address, char *out, size_t capacity) {
    int family;
    if (!address || !out || !capacity) return -1;
    family = address->family == 4 ? AF_INET : address->family == 6 ? AF_INET6 : 0;
    if (!family || !inet_ntop(family, address->address, out, (size_t)capacity)) {
        if (capacity) out[0] = '\0';
        return -1;
    }
    return 0;
}

static int tcp_publish_connection(FlatRuntimeTcp *tcp, uint64_t listener_source,
                                  uint64_t listener_id, uint64_t socket_id,
                                  uint64_t socket_source,
                                  const FlatTcpAddress *remote,
                                  const FlatTcpAddress *local) {
    char keys_storage[8][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    char remote_text[64] = "", local_text[64] = "";
    FlatValue values[8];
    static const char *names[] = {"transport", "listenerId", "socketId", "sourceId",
                                  "remoteAddress", "remotePort", "localAddress", "localPort"};
    int i;
    memset(values, 0, sizeof values);
    for (i = 0; i < 8; ++i) memcpy(keys_storage[i], names[i], strlen(names[i]) + 1);
    if (remote) (void)tcp_address_text(remote, remote_text, sizeof remote_text);
    if (local) (void)tcp_address_text(local, local_text, sizeof local_text);
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        flat_value_set_number(&values[1], (double)listener_id) != 0 ||
        flat_value_set_number(&values[2], (double)socket_id) != 0 ||
        flat_value_set_number(&values[3], (double)socket_source) != 0 ||
        flat_value_set_str_inline(&values[4], remote_text, strlen(remote_text)) != 0 ||
        flat_value_set_number(&values[5], remote ? remote->port : 0) != 0 ||
        flat_value_set_str_inline(&values[6], local_text, strlen(local_text)) != 0 ||
        flat_value_set_number(&values[7], local ? local->port : 0) != 0) return -1;
    return tcp_publish_object(tcp, listener_source, FLAT_SOCKET_EVENT_CONNECTION,
                              (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys_storage, values, 8);
}


static int tcp_publish_receive(FlatRuntimeTcp *tcp, uint64_t source_id,
                               const void *data, size_t length, int eof) {
    char keys_storage[3][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[3];
    static const char *names[] = {"transport", "data", "eof"};
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    uint32_t object_id = 0, data_id = 0;
    FlatValue payload;
    int i, rc = -1;
    memset(values, 0, sizeof values); memset(&payload, 0, sizeof payload);
    for (i = 0; i < 3; ++i) memcpy(keys_storage[i], names[i], strlen(names[i]) + 1);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!coll || !pool) goto done;
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        (length && (flat_pool_alloc_copy(pool, data, length, &data_id) != 0 ||
                    flat_value_set_str_ref(&values[1], data_id) != 0)) ||
        (!length && flat_value_set_str_inline(&values[1], "", 0) != 0) ||
        flat_value_set_bool(&values[2], eof) != 0) goto done;
    if (length) flat_value_retain(coll, pool, &values[1]);
    if (flat_obj_build(coll, pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys_storage,
                       values, 3, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = flat_runtime_socket_event_publish(tcp->runtime, source_id,
            FLAT_SOCKET_EVENT_RECEIVE, &payload, coll, pool, NULL);
done:
    flat_value_release(coll, pool, &payload);
    flat_value_release(coll, pool, &values[1]);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static int tcp_publish_error(FlatRuntimeTcp *tcp, uint64_t source_id,
                             const char *operation, const char *category,
                             const char *message) {
    char keys_storage[4][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[4];
    static const char *names[] = {"transport", "operation", "category", "message"};
    int i;
    memset(values, 0, sizeof values);
    for (i = 0; i < 4; ++i) memcpy(keys_storage[i], names[i], strlen(names[i]) + 1);
    if (flat_value_set_str_inline(&values[0], "tcp", 3) != 0 ||
        flat_value_set_str_inline(&values[1], operation, strlen(operation)) != 0 ||
        flat_value_set_str_inline(&values[2], category, strlen(category)) != 0 ||
        flat_value_set_str_inline(&values[3], message, strlen(message)) != 0) return -1;
    return tcp_publish_object(tcp, source_id, FLAT_SOCKET_EVENT_ERROR,
                              (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys_storage, values, 4);
}

static int tcp_publish_simple(FlatRuntimeTcp *tcp, uint64_t source_id,
                              FlatSocketEvent event) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value; int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_value_set_null(&value) == 0)
        rc = flat_runtime_socket_event_publish(tcp->runtime, source_id, event,
                                                &value, coll, pool, NULL);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static void tcp_peer_unlink_locked(FlatRuntimeTcp *tcp, TcpPeer *peer) {
    TcpPeer **link;
    for (link = &tcp->peers; *link; link = &(*link)->next) {
        if (*link == peer) { *link = peer->next; if (tcp->peer_count) tcp->peer_count--; break; }
    }
    if (tcp->queued_bytes >= peer->queued_bytes) tcp->queued_bytes -= peer->queued_bytes;
    else tcp->queued_bytes = 0;
}
static void tcp_peer_free(TcpPeer *peer) {
    if (!peer) return;
    if (peer->descriptor != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(peer->descriptor);
    if (peer->output) flat_tcp_buffer_destroy(peer->output);
    free(peer);
}

static void tcp_io_callback(void *context, const FlatIoEvent *event) {
    FlatRuntimeTcp *tcp = (FlatRuntimeTcp *)context;
    if (!tcp || !event || !event->token) return;
    if (!(event->token & TCP_PEER_TOKEN)) {
        uint64_t listener_id = event->token;
        unsigned accepted = 0;
        while (accepted++ < TCP_ACCEPT_BATCH) {
            TcpListener *listener;
            TcpPeer *peer;
            FlatTcpDescriptor fd = FLAT_TCP_INVALID_DESCRIPTOR;
            FlatTcpAddress remote, local;
            uint64_t socket_source = 0, socket_id = 0;
            int arc;
            memset(&remote, 0, sizeof remote); memset(&local, 0, sizeof local);
            flat_mutex_lock(&tcp->mutex);
            listener = tcp_find_listener(tcp, listener_id);
            if (!listener || !listener->active || tcp->destroying) { flat_mutex_unlock(&tcp->mutex); break; }
            arc = flat_tcp_socket_accept(listener->descriptor, &fd, &remote);
            if (arc != 0) {
                uint64_t listener_source = listener->source_id;
                if (arc < 0) {
                    listener->active = 0;
                    (void)flat_io_service_remove(tcp->service, (intptr_t)listener->descriptor);
                    (void)flat_tcp_socket_close(listener->descriptor);
                    listener->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
                }
                flat_mutex_unlock(&tcp->mutex);
                if (arc < 0) (void)tcp_publish_error(tcp, listener_source, "accept", "io",
                                                     "TCP listener accept failed");
                break;
            }
            peer = (TcpPeer *)calloc(1, sizeof *peer);
            if (peer) peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
            if (!peer || !(peer->output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX)) ||
                flat_runtime_allocate_socket_source_id(tcp->runtime, &socket_source) != 0 ||
                !(socket_id = tcp_next_id(tcp))) {
                flat_mutex_unlock(&tcp->mutex);
                if (peer) tcp_peer_free(peer);
                if (fd != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(fd);
                continue;
            }
            peer->id = socket_id; peer->source_id = socket_source;
            peer->listener_id = listener_id; peer->descriptor = fd;
            if (flat_tcp_socket_get_local_address(fd, &local) != 0) {
                flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer); continue;
            }
            peer->next = tcp->peers; tcp->peers = peer; tcp->peer_count++;
            if (flat_io_service_add(tcp->service, (intptr_t)fd, FLAT_IO_EVENT_READ,
                                    TCP_PEER_TOKEN | socket_id) != 0) {
                tcp_peer_unlink_locked(tcp, peer);
                flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer); continue;
            }
            peer->registered = 1;
            {
                uint64_t listener_source = listener->source_id;
                int publish_rc = tcp_publish_connection(tcp, listener_source, listener_id,
                                              socket_id, socket_source, &remote, &local);
                if (publish_rc < 0 || tcp_publish_simple(tcp, socket_source,
                                                          FLAT_SOCKET_EVENT_OPEN) < 0) {
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    tcp_peer_unlink_locked(tcp, peer);
                    peer->closed = 1;
                    flat_mutex_unlock(&tcp->mutex);
                    tcp_peer_free(peer);
                    (void)tcp_publish_error(tcp, listener_source, "accept", "overflow",
                                            "TCP connection event could not be queued");
                    continue;
                }
                flat_mutex_unlock(&tcp->mutex);
            }
        }
        return;
    }
    {
        uint64_t peer_id = event->token & ~TCP_PEER_TOKEN;
        unsigned char buffer[TCP_READ_CHUNK];
        for (;;) {
            TcpPeer *peer;
            long n = FLAT_TCP_IO_WOULD_BLOCK;
            int close_now = 0, publish_eof = 0;
            const char *error_operation = "io";
            const char *error_category = "io";
            const char *error_message = "TCP peer transport failed";
            uint64_t source_id = 0;
            flat_mutex_lock(&tcp->mutex);
            peer = tcp_find_peer(tcp, peer_id);
            if (!peer || peer->closed) { flat_mutex_unlock(&tcp->mutex); return; }
            source_id = peer->source_id;
            if ((event->events & (FLAT_IO_EVENT_READ | FLAT_IO_EVENT_HANGUP | FLAT_IO_EVENT_ERROR)) && !peer->read_eof)
                n = flat_tcp_socket_read(peer->descriptor, buffer, sizeof buffer);
            if (n > 0) {
                if (tcp_publish_receive(tcp, source_id, buffer, (size_t)n, 0) < 0) {
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    tcp_peer_unlink_locked(tcp, peer); peer->closed = 1;
                    flat_mutex_unlock(&tcp->mutex);
                    tcp_peer_free(peer);
                    (void)tcp_publish_error(tcp, source_id, "receive", "overflow",
                                            "TCP receive event queue rejected stream bytes; peer closed");
                    (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                    return;
                }
                flat_mutex_unlock(&tcp->mutex);
                continue;
            }
            if (n == FLAT_TCP_IO_EOF) {
                peer->read_eof = 1; publish_eof = 1;
            } else if (n == FLAT_TCP_IO_ERROR) {
                close_now = 1; error_operation = "read";
            }
            if ((event->events & FLAT_IO_EVENT_WRITE) && peer->queued_bytes) {
                unsigned char out[TCP_READ_CHUNK];
                size_t pending = flat_tcp_buffer_peek(peer->output, out, sizeof out);
                long written = pending ? flat_tcp_socket_write(peer->descriptor, out, pending) : 0;
                if (written > 0) {
                    unsigned char discard[TCP_READ_CHUNK];
                    (void)flat_tcp_buffer_read(peer->output, discard, (size_t)written);
                    peer->queued_bytes -= (size_t)written;
                    if (tcp->queued_bytes >= (size_t)written) tcp->queued_bytes -= (size_t)written;
                } else if (written == FLAT_TCP_IO_ERROR) { close_now = 1; error_operation = "write"; }
            }
            if (peer->write_closing && peer->queued_bytes == 0) {
                if (flat_tcp_socket_shutdown_write(peer->descriptor) != 0) {
                    close_now = 1; error_operation = "shutdown";
                }
            }
            if (peer->read_eof && peer->queued_bytes == 0) {
                if (peer->registered) {
                    if (flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor) != 0) {
                        close_now = 1; error_operation = "poller";
                    }
                    else peer->registered = 0;
                }
            } else {
                unsigned wanted = (peer->read_eof ? 0u : FLAT_IO_EVENT_READ) |
                                  (peer->queued_bytes ? FLAT_IO_EVENT_WRITE : 0u);
                if (peer->registered && flat_io_service_modify(tcp->service,
                    (intptr_t)peer->descriptor, wanted, TCP_PEER_TOKEN | peer_id) != 0) {
                    close_now = 1; error_operation = "poller";
                }
            }
            if (publish_eof && tcp_publish_receive(tcp, source_id, NULL, 0, 1) < 0) {
                close_now = 1;
                error_operation = "receive";
                error_category = "overflow";
                error_message = "TCP EOF event could not be queued; peer closed";
            }
            if (close_now) {
                (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                tcp_peer_unlink_locked(tcp, peer); peer->closed = 1;
                flat_mutex_unlock(&tcp->mutex);
                tcp_peer_free(peer);
                (void)tcp_publish_error(tcp, source_id, error_operation, error_category, error_message);
                (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                return;
            }
            flat_mutex_unlock(&tcp->mutex);
            return;
        }
    }
}

FlatRuntimeTcp *flat_runtime_tcp_create(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp;
    if (!runtime) return NULL;
    tcp = (FlatRuntimeTcp *)calloc(1, sizeof *tcp);
    if (!tcp) return NULL;
    if (flat_mutex_init(&tcp->mutex) != 0) { free(tcp); return NULL; }
    if (flat_tcp_platform_init() != 0) { flat_mutex_destroy(&tcp->mutex); free(tcp); return NULL; }
    tcp->service = flat_io_service_create(tcp_io_callback, tcp);
    if (!tcp->service) {
        (void)flat_tcp_platform_cleanup(); flat_mutex_destroy(&tcp->mutex); free(tcp); return NULL;
    }
    tcp->runtime = runtime; tcp->next_id = 1;
    return tcp;
}

int flat_runtime_tcp_destroy(FlatRuntimeTcp *tcp) {
    TcpListener *l; TcpPeer *p;
    if (!tcp) return 0;
    flat_mutex_lock(&tcp->mutex); tcp->destroying = 1; flat_mutex_unlock(&tcp->mutex);
    if (tcp->service) {
        if (flat_io_service_destroy(tcp->service) != 0) return -1;
        tcp->service = NULL;
    }
    while ((l = tcp->listeners) != NULL) {
        tcp->listeners = l->next;
        if (l->descriptor != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(l->descriptor);
        free(l);
    }
    while ((p = tcp->peers) != NULL) {
        tcp->peers = p->next; tcp_peer_free(p);
    }
    (void)flat_tcp_platform_cleanup();
    flat_mutex_destroy(&tcp->mutex); free(tcp); return 0;
}

int flat_runtime_tcp_listen(FlatRuntime *runtime, const char *host, uint16_t port,
                            int backlog, uint64_t *out_listener_id,
                            uint64_t *out_source_id, uint16_t *out_bound_port) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    FlatTcpAddress address, bound;
    FlatTcpDescriptor descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    TcpListener *listener;
    uint64_t source_id;
    if (out_listener_id) *out_listener_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (out_bound_port) *out_bound_port = 0;
    if (!tcp || !out_listener_id || !out_source_id || !out_bound_port || backlog < 1 ||
        flat_tcp_address_parse(host, port, &address) != 0 ||
        flat_tcp_socket_listen(&address, backlog, &descriptor, &bound) != 0) return -1;
    listener = (TcpListener *)calloc(1, sizeof *listener);
    if (!listener || flat_runtime_allocate_socket_source_id(runtime, &source_id) != 0) {
        free(listener); flat_tcp_socket_close(descriptor); return -1;
    }
    flat_mutex_lock(&tcp->mutex);
    listener->id = tcp_next_id(tcp);
    if (!listener->id || tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex); free(listener); flat_tcp_socket_close(descriptor); return -1;
    }
    listener->source_id = source_id; listener->descriptor = descriptor;
    listener->bound_port = bound.port; listener->active = 1;
    if (flat_io_service_add(tcp->service, (intptr_t)descriptor, FLAT_IO_EVENT_READ, listener->id) != 0) {
        flat_mutex_unlock(&tcp->mutex); free(listener); flat_tcp_socket_close(descriptor); return -1;
    }
    listener->next = tcp->listeners; tcp->listeners = listener;
    if (!tcp->service_started) {
        if (flat_io_service_start(tcp->service) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)descriptor);
            tcp->listeners = listener->next;
            flat_mutex_unlock(&tcp->mutex); free(listener); flat_tcp_socket_close(descriptor); return -1;
        }
        tcp->service_started = 1;
    }
    *out_listener_id = listener->id; *out_source_id = source_id; *out_bound_port = bound.port;
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_listener_source(FlatRuntime *runtime, uint64_t listener_id,
                                     uint64_t *out_source_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpListener *l;
    if (out_source_id) *out_source_id = 0;
    if (!tcp || !out_source_id || !listener_id) return -1;
    flat_mutex_lock(&tcp->mutex); l = tcp_find_listener(tcp, listener_id);
    if (l && l->active) *out_source_id = l->source_id;
    flat_mutex_unlock(&tcp->mutex); return l && l->active ? 0 : -1;
}

int flat_runtime_tcp_listener_port(FlatRuntime *runtime, uint64_t listener_id,
                                   uint16_t *out_bound_port) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpListener *l;
    if (out_bound_port) *out_bound_port = 0;
    if (!tcp || !listener_id || !out_bound_port) return -1;
    flat_mutex_lock(&tcp->mutex); l = tcp_find_listener(tcp, listener_id);
    if (!l) { flat_mutex_unlock(&tcp->mutex); return -1; }
    *out_bound_port = l->bound_port;
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_stop(FlatRuntime *runtime, uint64_t listener_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpListener *l;
    if (!tcp || !listener_id) return -1;
    flat_mutex_lock(&tcp->mutex); l = tcp_find_listener(tcp, listener_id);
    if (!l || !l->active) { flat_mutex_unlock(&tcp->mutex); return -1; }
    l->active = 0;
    (void)flat_io_service_remove(tcp->service, (intptr_t)l->descriptor);
    (void)flat_tcp_socket_close(l->descriptor); l->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_send(FlatRuntime *runtime, uint64_t socket_id,
                          const void *data, size_t length) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpPeer *p;
    unsigned wanted;
    if (!tcp || !socket_id || (!data && length)) return -1;
    flat_mutex_lock(&tcp->mutex); p = tcp_find_peer(tcp, socket_id);
    if (p && !length) {
        int rc = (!p->closed && !p->write_closing) ? 0 : -1;
        flat_mutex_unlock(&tcp->mutex); return rc;
    }
    if (!p || p->closed || p->write_closing || p->queued_bytes + length > TCP_PEER_QUEUE_MAX ||
        tcp->queued_bytes + length > TCP_RUNTIME_QUEUE_MAX) {
        int rc = p && !p->closed && !p->write_closing ? 1 : -1;
        flat_mutex_unlock(&tcp->mutex); return rc;
    }
    if (flat_tcp_buffer_append(p->output, data, length) != 0) { flat_mutex_unlock(&tcp->mutex); return 1; }
    p->queued_bytes += length; tcp->queued_bytes += length;
    wanted = (p->read_eof ? 0u : FLAT_IO_EVENT_READ) | FLAT_IO_EVENT_WRITE;
    if (p->registered) {
        if (flat_io_service_modify(tcp->service, (intptr_t)p->descriptor, wanted,
                                   TCP_PEER_TOKEN | socket_id) != 0) {
            uint64_t source = p->source_id;
            (void)flat_io_service_remove(tcp->service, (intptr_t)p->descriptor);
            tcp_peer_unlink_locked(tcp, p); p->closed = 1;
            flat_mutex_unlock(&tcp->mutex); tcp_peer_free(p);
            (void)tcp_publish_error(tcp, source, "send", "io", "unable to arm TCP writable event");
            (void)tcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
            return -1;
        }
    } else {
        if (flat_io_service_add(tcp->service, (intptr_t)p->descriptor, wanted,
                                TCP_PEER_TOKEN | socket_id) != 0) {
            uint64_t source = p->source_id;
            tcp_peer_unlink_locked(tcp, p); p->closed = 1;
            flat_mutex_unlock(&tcp->mutex); tcp_peer_free(p);
            (void)tcp_publish_error(tcp, source, "send", "io", "unable to re-register TCP peer");
            (void)tcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
            return -1;
        }
        p->registered = 1;
    }
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_shutdown_write(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpPeer *p;
    if (!tcp || !socket_id) return -1;
    flat_mutex_lock(&tcp->mutex); p = tcp_find_peer(tcp, socket_id);
    if (!p || p->closed || p->write_closing) { flat_mutex_unlock(&tcp->mutex); return -1; }
    p->write_closing = 1;
    if (!p->queued_bytes && flat_tcp_socket_shutdown_write(p->descriptor) != 0) {
        p->write_closing = 0;
        flat_mutex_unlock(&tcp->mutex); return -1;
    }
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_close(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpPeer *p; uint64_t source;
    if (!tcp || !socket_id) return -1;
    flat_mutex_lock(&tcp->mutex); p = tcp_find_peer(tcp, socket_id);
    if (!p || p->closed) { flat_mutex_unlock(&tcp->mutex); return -1; }
    source = p->source_id; p->closed = 1;
    if (p->registered) (void)flat_io_service_remove(tcp->service, (intptr_t)p->descriptor);
    tcp_peer_unlink_locked(tcp, p); flat_mutex_unlock(&tcp->mutex);
    tcp_peer_free(p); (void)tcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE); return 0;
}

int flat_runtime_tcp_listener_state(FlatRuntime *runtime, uint64_t listener_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpListener *l; int state = 0;
    if (!tcp || !listener_id) return 0;
    flat_mutex_lock(&tcp->mutex); l = tcp_find_listener(tcp, listener_id);
    if (l) state = l->active ? 1 : 2;
    flat_mutex_unlock(&tcp->mutex); return state;
}
int flat_runtime_tcp_peer_state(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime); TcpPeer *p; int state = 0;
    if (!tcp || !socket_id) return 0;
    flat_mutex_lock(&tcp->mutex); p = tcp_find_peer(tcp, socket_id);
    if (p) state = p->read_eof ? 2 : 1;
    flat_mutex_unlock(&tcp->mutex); return state;
}
