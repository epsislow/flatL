#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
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
#include <time.h>
#ifndef _WIN32
#include <netdb.h>
#include <arpa/inet.h>
#endif

#define UDP_ID_MAX UINT64_C(9007199254740991)
#define UDP_DATAGRAM_MAX 65507u /* Portable IPv4 UDP payload maximum. */
#define UDP_BATCH_MAX 16u
#define UDP_SEND_QUEUE_BYTES_MAX (256u * 1024u)
#define UDP_RUNTIME_QUEUE_BYTES_MAX (4u * 1024u * 1024u)
#define UDP_SEND_QUEUE_COUNT_MAX 128u
#define UDP_RUNTIME_QUEUE_COUNT_MAX 2048u
#define UDP_RESOLVER_WORKERS 2u
#define UDP_RESOLVER_QUEUE_MAX 32u
#define UDP_HOST_MAX 253u
#define UDP_RESOLVER_ADDRESS_MAX 16u

typedef struct UdpDatagram {
    unsigned char *data;
    size_t length;
    FlatTcpAddress destination;
    struct UdpDatagram *next;
} UdpDatagram;

typedef struct UdpResolveJob {
    uint64_t socket_id;
    uint16_t port;
    char *host;
    unsigned char *data;
    size_t length;
    struct UdpResolveJob *next;
} UdpResolveJob;

typedef struct UdpSocket {
    uint64_t id, source_id;
    FlatUdpDescriptor descriptor;
    FlatTcpAddress local;
    unsigned char *pending;
    size_t pending_length;
    FlatTcpAddress pending_remote;
    UdpDatagram *send_head, *send_tail;
    size_t send_bytes, send_count;
    int registered, paused, closed;
    struct UdpSocket *next;
} UdpSocket;

struct FlatRuntimeUdp {
    FlatRuntime *runtime;
    FlatMutex mutex;
    FlatCond resolver_cond;
    FlatThread resolver_threads[UDP_RESOLVER_WORKERS];
    unsigned resolver_thread_count;
    int resolver_started, resolver_stopping;
    UdpResolveJob *resolver_head, *resolver_tail;
    size_t resolver_queued;
    FlatIoService *service;
    UdpSocket *sockets;
    uint64_t next_id;
    size_t queued_bytes, queued_count;
    int destroying, service_started, test_force_would_block;
    uint64_t test_fail_send_socket_id;
    unsigned test_alloc_fail_at, test_alloc_count;
    size_t test_receive_capacity;
    int test_resolver_hold;
    char test_resolver_candidates[2][46];
    unsigned test_resolver_candidate_count;
    unsigned test_resolver_active;
};

static int udp_test_should_fail_alloc(FlatRuntimeUdp *u) {
#ifdef FLAT_RUNTIME_TESTING
    if (u && u->test_alloc_fail_at) {
        unsigned current = ++u->test_alloc_count;
        if (current == u->test_alloc_fail_at) {
            u->test_alloc_fail_at = 0;
            return 1;
        }
    }
#else
    (void)u;
#endif
    return 0;
}
static void *udp_owned_malloc(FlatRuntimeUdp *u, size_t size) {
    return udp_test_should_fail_alloc(u) ? NULL : malloc(size);
}
static void *udp_owned_calloc(FlatRuntimeUdp *u, size_t count, size_t size) {
    return udp_test_should_fail_alloc(u) ? NULL : calloc(count, size);
}
/* Keep event-container allocation boundaries injectable in native tests. */
static FlatCollectionPool *udp_event_coll_create(FlatRuntimeUdp *u) {
    return udp_test_should_fail_alloc(u) ? NULL : flat_coll_create();
}
static FlatStringPool *udp_event_pool_create(FlatRuntimeUdp *u) {
    return udp_test_should_fail_alloc(u) ? NULL : flat_pool_create();
}
static int udp_event_pool_copy(FlatRuntimeUdp *u, FlatStringPool *pool,
                               const void *data, size_t length, uint32_t *out_id) {
    return udp_test_should_fail_alloc(u) ? -1 : flat_pool_alloc_copy(pool, data, length, out_id);
}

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
    FlatCollectionPool *coll = udp_event_coll_create(u);
    FlatStringPool *pool = udp_event_pool_create(u);
    uint32_t object_id = 0, data_id = 0;
    int i, rc = -1;
    memset(values, 0, sizeof values); memset(&payload, 0, sizeof payload);
    if (!coll || !pool) goto done;
    for (i = 0; i < 6; ++i) memcpy(keys[i], names[i], strlen(names[i]) + 1);
    if (udp_address_text(remote, remote_text, sizeof remote_text) != 0 ||
        udp_address_text(&s->local, local_text, sizeof local_text) != 0 ||
        flat_value_set_str_inline(&values[0], "udp", 3) != 0 ||
        (length && udp_event_pool_copy(u, pool, data, length, &data_id) != 0) ||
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
    FlatValue values[4]; FlatCollectionPool *coll = udp_event_coll_create(u);
    FlatStringPool *pool = udp_event_pool_create(u); uint32_t object_id = 0;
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

/* Publish asynchronous errors while holding the registry lock. This makes
 * the error-vs-close ordering linearizable: once udpClose removes a socket,
 * no delayed resolver/I/O path can publish a later error for its source. */
static int udp_publish_error_if_open(FlatRuntimeUdp *u, uint64_t socket_id,
                                     const char *operation, const char *category,
                                     const char *message) {
    UdpSocket *s;
    int rc = -1;
    if (!u || !socket_id) return -1;
    flat_mutex_lock(&u->mutex);
    s = udp_find(u, socket_id);
    if (s && !s->closed && !u->destroying)
        rc = udp_publish_error(u, s->source_id, operation, category, message);
    flat_mutex_unlock(&u->mutex);
    return rc;
}

static void udp_datagram_free(UdpDatagram *d) { if (d) { free(d->data); free(d); } }

/* Attempt one already-resolved destination. Resolver fallback must not publish
 * a per-address send error: a later candidate may still accept the datagram.
 * The resolver publishes one aggregate error only after every candidate fails. */
static int udp_send_to_address(FlatRuntimeUdp *u, uint64_t id,
                               const FlatTcpAddress *destination,
                               const void *data, size_t length,
                               int publish_send_error) {
    UdpSocket *s;
    long n;
    UdpDatagram *d;
    unsigned wanted;
    if (!u || !id || !destination || (!data && length) || length > UDP_DATAGRAM_MAX)
        return -1;
    flat_mutex_lock(&u->mutex);
    s = udp_find(u, id);
    if (!s || s->closed || u->destroying) {
        flat_mutex_unlock(&u->mutex);
        return -1;
    }
    if (!s->send_head) {
        if (u->test_force_would_block) n = FLAT_UDP_IO_WOULD_BLOCK;
        else if (u->test_fail_send_socket_id == s->id) {
            u->test_fail_send_socket_id = 0;
            n = FLAT_UDP_IO_ERROR;
        } else n = flat_udp_socket_send_to(s->descriptor, destination, data, length);
        if (n == (long)length) {
            flat_mutex_unlock(&u->mutex);
            return 0;
        }
        if (n != FLAT_UDP_IO_WOULD_BLOCK) {
            if (publish_send_error)
                (void)udp_publish_error(u, s->source_id, "send", "io", "UDP datagram send failed");
            flat_mutex_unlock(&u->mutex);
            return -1;
        }
    }
    if (s->send_count >= UDP_SEND_QUEUE_COUNT_MAX ||
        u->queued_count >= UDP_RUNTIME_QUEUE_COUNT_MAX ||
        length > UDP_SEND_QUEUE_BYTES_MAX - s->send_bytes ||
        length > UDP_RUNTIME_QUEUE_BYTES_MAX - u->queued_bytes) {
        flat_mutex_unlock(&u->mutex);
        return 1;
    }
    d = (UdpDatagram *)udp_owned_calloc(u, 1, sizeof *d);
    if (!d) { flat_mutex_unlock(&u->mutex); return 1; }
    d->data = (unsigned char *)udp_owned_malloc(u, length ? length : 1);
    if (!d->data) { free(d); flat_mutex_unlock(&u->mutex); return 1; }
    if (length) memcpy(d->data, data, length);
    d->length = length;
    d->destination = *destination;
    if (s->send_tail) s->send_tail->next = d; else s->send_head = d;
    s->send_tail = d;
    s->send_bytes += length;
    s->send_count++;
    u->queued_bytes += length;
    u->queued_count++;
    wanted = (s->paused ? 0u : FLAT_IO_EVENT_READ) | FLAT_IO_EVENT_WRITE;
    if (s->registered) n = flat_io_service_modify(u->service, (intptr_t)s->descriptor, wanted, s->id);
    else { n = flat_io_service_add(u->service, (intptr_t)s->descriptor, wanted, s->id); if (n == 0) s->registered = 1; }
    if (n != 0) {
        UdpDatagram **link;
        for (link = &s->send_head; *link && *link != d; link = &(*link)->next) {}
        if (*link) *link = NULL;
        s->send_tail = NULL;
        { UdpDatagram *it; for (it = s->send_head; it; it = it->next) s->send_tail = it; }
        s->send_bytes -= length;
        s->send_count--;
        u->queued_bytes -= length;
        u->queued_count--;
        udp_datagram_free(d);
        flat_mutex_unlock(&u->mutex);
        return -1;
    }
    flat_mutex_unlock(&u->mutex);
    return 0;
}
static void udp_queue_clear(FlatRuntimeUdp *u, UdpSocket *s) {
    UdpDatagram *d;
    while ((d = s->send_head) != NULL) {
        s->send_head = d->next;
        if (u->queued_bytes >= d->length) u->queued_bytes -= d->length; else u->queued_bytes = 0;
        if (u->queued_count) u->queued_count--;
        udp_datagram_free(d);
    }
    s->send_tail = NULL; s->send_bytes = s->send_count = 0;
}

static void udp_io_callback(void *context, const FlatIoEvent *event) {
    FlatRuntimeUdp *u = (FlatRuntimeUdp *)context;
    UdpSocket *s;
    unsigned count;
    unsigned char buffer[UDP_DATAGRAM_MAX];
    size_t receive_capacity;
    if (!u || !event || !event->token) return;
    flat_mutex_lock(&u->mutex);
    s = udp_find(u, event->token);
    if (!s || s->closed || u->destroying || s->paused) { flat_mutex_unlock(&u->mutex); return; }
    if ((event->events & FLAT_IO_EVENT_WRITE) && s->send_head) {
        unsigned sent;
        for (sent = 0; sent < UDP_BATCH_MAX && s->send_head; ++sent) {
            UdpDatagram *d = s->send_head;
            long n;
            if (u->test_force_would_block) n = FLAT_UDP_IO_WOULD_BLOCK;
            else if (u->test_fail_send_socket_id == s->id) {
                u->test_fail_send_socket_id = 0;
                n = FLAT_UDP_IO_ERROR;
            } else n = flat_udp_socket_send_to(s->descriptor, &d->destination, d->data, d->length);
            if (n == FLAT_UDP_IO_WOULD_BLOCK) break;
            s->send_head = d->next; if (!s->send_head) s->send_tail = NULL;
            if (s->send_bytes >= d->length) s->send_bytes -= d->length; else s->send_bytes = 0;
            if (u->queued_bytes >= d->length) u->queued_bytes -= d->length; else u->queued_bytes = 0;
            if (s->send_count) s->send_count--;
            if (u->queued_count) u->queued_count--;
            if (n != (long)d->length) { uint64_t source = s->source_id; udp_datagram_free(d); (void)udp_publish_error(u, source, "send", "io", "UDP datagram send failed"); }
            else udp_datagram_free(d);
        }
        if (s->registered) {
            unsigned wanted = (s->paused ? 0u : FLAT_IO_EVENT_READ) | (s->send_head ? FLAT_IO_EVENT_WRITE : 0u);
            if (wanted) (void)flat_io_service_modify(u->service, (intptr_t)s->descriptor, wanted, s->id);
            else { (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor); s->registered = 0; }
        }
    }
    flat_mutex_unlock(&u->mutex);
    if (!(event->events & FLAT_IO_EVENT_READ)) return;
    for (count = 0; count < UDP_BATCH_MAX; ++count) {
        FlatTcpAddress remote;
        long n;
        int rc;
        flat_mutex_lock(&u->mutex);
        s = udp_find(u, event->token);
        if (!s || s->closed || s->paused || u->destroying) { flat_mutex_unlock(&u->mutex); return; }
        receive_capacity = u->test_receive_capacity ? u->test_receive_capacity : sizeof buffer;
        n = flat_udp_socket_receive_from(s->descriptor, buffer, receive_capacity, &remote);
        if (n == FLAT_UDP_IO_WOULD_BLOCK) { flat_mutex_unlock(&u->mutex); return; }
        if (n == FLAT_UDP_IO_TRUNCATED) {
            uint64_t socket_id = s->id;
            flat_mutex_unlock(&u->mutex);
            /* Never publish partial datagram bytes as a complete message. */
            (void)udp_publish_error_if_open(u, socket_id, "receive", "truncated",
                                            "UDP datagram exceeded the runtime receive limit and was discarded");
            continue;
        }
        if (n < 0) { flat_mutex_unlock(&u->mutex); return; }
        rc = udp_publish_receive(u, s, buffer, (size_t)n, &remote);
        if (rc == -2) {
            s->pending = (unsigned char *)udp_owned_malloc(u, n ? (size_t)n : 1);
            if (s->pending) { if (n) memcpy(s->pending, buffer, (size_t)n); s->pending_length = (size_t)n; s->pending_remote = remote; s->paused = 1; s->registered = 0; (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor); }
            else { uint64_t socket_id = s->id; flat_mutex_unlock(&u->mutex); (void)udp_publish_error_if_open(u, socket_id, "receive", "io", "UDP pending datagram allocation failed"); return; }
            flat_mutex_unlock(&u->mutex);
            return;
        }
        if (rc < 0) { uint64_t socket_id = s->id; s->paused = 1; s->registered = 0; (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor); flat_mutex_unlock(&u->mutex); (void)udp_publish_error_if_open(u, socket_id, "receive", rc == -3 ? "overflow" : "io", "UDP receive event could not be queued"); return; }
        flat_mutex_unlock(&u->mutex);
    }
}


static void udp_resolve_job_free(UdpResolveJob *job) {
    if (!job) return;
    free(job->host); free(job->data); free(job);
}

static void *udp_resolver_worker(void *opaque) {
    FlatRuntimeUdp *u = (FlatRuntimeUdp *)opaque;
    for (;;) {
        UdpResolveJob *job;
        struct addrinfo hints, *results = NULL, *it;
        char service[8];
        int gai_rc = 0, attempts = 0, sent = 0;
        char test_candidates[2][46];
        unsigned test_candidate_count = 0, candidate_index;
        flat_mutex_lock(&u->mutex);
        while (!u->resolver_stopping && !u->resolver_head)
            if (flat_cond_wait(&u->resolver_cond, &u->mutex) != 0) u->resolver_stopping = 1;
        if (u->resolver_stopping) { flat_mutex_unlock(&u->mutex); break; }
        job = u->resolver_head; u->resolver_head = job->next;
        if (!u->resolver_head) u->resolver_tail = NULL;
        if (u->resolver_queued) u->resolver_queued--;
        u->test_resolver_active++;
        while (u->test_resolver_hold && !u->resolver_stopping)
            if (flat_cond_wait(&u->resolver_cond, &u->mutex) != 0) u->resolver_stopping = 1;
        if (u->resolver_stopping) {
            if (u->test_resolver_active) u->test_resolver_active--;
            flat_mutex_unlock(&u->mutex); udp_resolve_job_free(job); break;
        }
        test_candidate_count = u->test_resolver_candidate_count;
        if (test_candidate_count) {
            memcpy(test_candidates, u->test_resolver_candidates, sizeof test_candidates);
            u->test_resolver_candidate_count = 0;
        }
        flat_mutex_unlock(&u->mutex);

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_DGRAM; hints.ai_protocol = IPPROTO_UDP;
        snprintf(service, sizeof service, "%u", (unsigned)job->port);
        if (test_candidate_count) {
            /* Native tests can inject an explicit resolver result list. This
             * exercises the real candidate loop without depending on localhost
             * family availability or getaddrinfo ordering on the host. */
            for (candidate_index = 0; candidate_index < test_candidate_count; ++candidate_index) {
                FlatTcpAddress parsed;
                attempts++;
                if (flat_tcp_address_parse(test_candidates[candidate_index], job->port, &parsed) != 0)
                    continue;
                if (udp_send_to_address(u, job->socket_id, &parsed,
                                        job->data, job->length, 0) == 0) {
                    sent = 1;
                    break;
                }
            }
        } else {
            gai_rc = getaddrinfo(job->host, service, &hints, &results);
            if (gai_rc == 0) {
                for (it = results; it && attempts < (int)UDP_RESOLVER_ADDRESS_MAX; it = it->ai_next) {
                    char numeric[INET6_ADDRSTRLEN];
                    const void *addr = NULL;
                    FlatTcpAddress parsed;
                    if (it->ai_family != AF_INET && it->ai_family != AF_INET6) continue;
                    if (it->ai_family == AF_INET) addr = &((struct sockaddr_in *)it->ai_addr)->sin_addr;
                    else addr = &((struct sockaddr_in6 *)it->ai_addr)->sin6_addr;
                    if (!inet_ntop(it->ai_family, addr, numeric, sizeof numeric)) continue;
                    attempts++;
                    if (flat_tcp_address_parse(numeric, job->port, &parsed) != 0) continue;
                    if (udp_send_to_address(u, job->socket_id, &parsed,
                                            job->data, job->length, 0) == 0) {
                        sent = 1;
                        break;
                    }
                }
                freeaddrinfo(results);
            }
        }
        if (!sent) {
            (void)udp_publish_error_if_open(u, job->socket_id, "resolve",
                                            gai_rc == 0 ? "unreachable" : "resolve",
                                            gai_rc == 0 ? "No usable UDP destination address accepted the datagram" : "UDP destination hostname resolution failed");
        }
        udp_resolve_job_free(job);
        flat_mutex_lock(&u->mutex);
        if (u->test_resolver_active) u->test_resolver_active--;
        (void)flat_cond_broadcast(&u->resolver_cond);
        flat_mutex_unlock(&u->mutex);
    }
    return NULL;
}

static int udp_resolver_start_locked(FlatRuntimeUdp *u) {
    unsigned i;
    if (u->resolver_started) return 0;
    if (!flat_threads_supported()) return -1;
    u->resolver_stopping = 0;
    for (i = 0; i < UDP_RESOLVER_WORKERS; ++i) {
        if (flat_thread_create(&u->resolver_threads[i], udp_resolver_worker, u) != 0) {
            u->resolver_stopping = 1; (void)flat_cond_broadcast(&u->resolver_cond);
            while (u->resolver_thread_count) (void)flat_thread_join(&u->resolver_threads[--u->resolver_thread_count]);
            u->resolver_stopping = 0; return -1;
        }
        u->resolver_thread_count++;
    }
    u->resolver_started = 1;
    return 0;
}

static int udp_resolver_enqueue(FlatRuntimeUdp *u, uint64_t socket_id, const char *host,
                                uint16_t port, const void *data, size_t length) {
    size_t host_len = strlen(host);
    UdpResolveJob *job;
    if (!host_len || host_len > UDP_HOST_MAX) return -1;
    job = (UdpResolveJob *)udp_owned_calloc(u, 1, sizeof *job);
    if (!job) return 1;
    job->host = (char *)udp_owned_malloc(u, host_len + 1);
    job->data = (unsigned char *)udp_owned_malloc(u, length ? length : 1);
    if (!job->host || !job->data) { udp_resolve_job_free(job); return 1; }
    memcpy(job->host, host, host_len + 1);
    if (length) memcpy(job->data, data, length);
    job->length = length; job->port = port; job->socket_id = socket_id;
    flat_mutex_lock(&u->mutex);
    if (u->destroying || u->resolver_queued >= UDP_RESOLVER_QUEUE_MAX ||
        udp_resolver_start_locked(u) != 0 || !udp_find(u, socket_id)) {
        flat_mutex_unlock(&u->mutex); udp_resolve_job_free(job); return 1;
    }
    if (u->resolver_tail) u->resolver_tail->next = job; else u->resolver_head = job;
    u->resolver_tail = job; u->resolver_queued++;
    (void)flat_cond_signal(&u->resolver_cond);
    flat_mutex_unlock(&u->mutex);
    return 0;
}

FlatRuntimeUdp *flat_runtime_udp_create(FlatRuntime *runtime) {
    FlatRuntimeUdp *u;
    if (!runtime) return NULL;
    u = (FlatRuntimeUdp *)calloc(1, sizeof *u);
    if (!u) return NULL;
    if (flat_mutex_init(&u->mutex) != 0) { free(u); return NULL; }
    if (flat_cond_init(&u->resolver_cond) != 0) { flat_mutex_destroy(&u->mutex); free(u); return NULL; }
    if (flat_udp_platform_init() != 0) { flat_cond_destroy(&u->resolver_cond); flat_mutex_destroy(&u->mutex); free(u); return NULL; }
    u->service = flat_io_service_create(udp_io_callback, u);
    if (!u->service) { flat_udp_platform_cleanup(); flat_cond_destroy(&u->resolver_cond); flat_mutex_destroy(&u->mutex); free(u); return NULL; }
    u->runtime = runtime; u->next_id = 1;
    return u;
}
int flat_runtime_udp_destroy(FlatRuntimeUdp *u) {
    UdpSocket *s;
    if (!u) return 0;
    flat_mutex_lock(&u->mutex); u->destroying = 1; u->resolver_stopping = 1;
    (void)flat_cond_broadcast(&u->resolver_cond); flat_mutex_unlock(&u->mutex);
    while (u->resolver_thread_count) if (flat_thread_join(&u->resolver_threads[--u->resolver_thread_count]) != 0) return -1;
    while (u->resolver_head) { UdpResolveJob *job = u->resolver_head; u->resolver_head = job->next; udp_resolve_job_free(job); }
    if (u->service && flat_io_service_destroy(u->service) != 0) return -1;
    while ((s = u->sockets) != NULL) { u->sockets = s->next; if (s->descriptor != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(s->descriptor); free(s->pending); udp_queue_clear(u, s); free(s); }
    (void)flat_udp_platform_cleanup(); flat_cond_destroy(&u->resolver_cond); flat_mutex_destroy(&u->mutex); free(u); return 0;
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
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    FlatTcpAddress destination;
    if (!u || !id || !host || (!data && length) || length > UDP_DATAGRAM_MAX) return -1;
    if (flat_tcp_address_parse(host, port, &destination) != 0)
        return udp_resolver_enqueue(u, id, host, port, data, length);
    return udp_send_to_address(u, id, &destination, data, length, 1);
}

int flat_runtime_udp_close(FlatRuntime *runtime, uint64_t id) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket **link, *s; uint64_t source;
    if (!u || !id) return -1;
    flat_mutex_lock(&u->mutex);
    for (link = &u->sockets; *link && (*link)->id != id; link = &(*link)->next) {}
    s = *link; if (!s) { flat_mutex_unlock(&u->mutex); return -1; }
    *link = s->next; source = s->source_id; s->closed = 1;
    if (s->registered) (void)flat_io_service_remove(u->service, (intptr_t)s->descriptor);
    udp_queue_clear(u, s);
    flat_mutex_unlock(&u->mutex);
    flat_udp_socket_close(s->descriptor); free(s->pending); free(s);
    { FlatCollectionPool *c = flat_coll_create(); FlatStringPool *p = flat_pool_create(); FlatValue v; int rc = -1; memset(&v, 0, sizeof v); if (c && p && flat_value_set_null(&v) == 0) rc = flat_runtime_socket_event_publish(runtime, source, FLAT_SOCKET_EVENT_CLOSE, &v, c, p, NULL); if (c) flat_coll_destroy(c); if (p) flat_pool_destroy(p); return rc < 0 ? -1 : 0; }
}
int flat_runtime_udp_state(FlatRuntime *runtime, uint64_t id) { FlatRuntimeUdp *u = flat_runtime_udp_get(runtime); UdpSocket *s; int rc; if (!u) return -1; flat_mutex_lock(&u->mutex); s = udp_find(u, id); rc = s && !s->closed ? 1 : 0; flat_mutex_unlock(&u->mutex); return rc; }
int flat_runtime_udp_close_all(FlatRuntime *runtime) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    uint64_t id;
    if (!u) return 0;
    for (;;) {
        UdpSocket *socket;
        flat_mutex_lock(&u->mutex);
        socket = u->sockets;
        id = socket ? socket->id : 0;
        flat_mutex_unlock(&u->mutex);
        if (!id) break;
        if (flat_runtime_udp_close(runtime, id) != 0) return -1;
    }
    return 0;
}

void flat_runtime_udp_event_consumed(FlatRuntimeUdp *u, uint64_t source) {
    UdpSocket *s; int rc;
    if (!u || !source) return;
    flat_mutex_lock(&u->mutex);
    for (s = u->sockets; s && s->source_id != source; s = s->next) {}
    if (!s || !s->paused || !s->pending || u->destroying) { flat_mutex_unlock(&u->mutex); return; }
    rc = udp_publish_receive(u, s, s->pending, s->pending_length, &s->pending_remote);
    if (rc == -2) { flat_mutex_unlock(&u->mutex); return; }
    free(s->pending); s->pending = NULL; s->pending_length = 0; s->paused = 0;
    if (rc >= 0 && flat_io_service_add(u->service, (intptr_t)s->descriptor,
            FLAT_IO_EVENT_READ | (s->send_head ? FLAT_IO_EVENT_WRITE : 0u), s->id) == 0) s->registered = 1;
    else { s->paused = 1; }
    flat_mutex_unlock(&u->mutex);
}

#ifdef FLAT_RUNTIME_TESTING
void flat_runtime_udp_test_fail_alloc(FlatRuntime *runtime, unsigned allocation_index) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    if (!u) return;
    flat_mutex_lock(&u->mutex);
    u->test_alloc_count = 0;
    u->test_alloc_fail_at = allocation_index;
    flat_mutex_unlock(&u->mutex);
}
#endif

void flat_runtime_udp_test_receive_capacity(FlatRuntime *runtime, size_t capacity) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    if (!u || capacity > UDP_DATAGRAM_MAX) return;
    flat_mutex_lock(&u->mutex);
    u->test_receive_capacity = capacity;
    flat_mutex_unlock(&u->mutex);
}

void flat_runtime_udp_test_force_would_block(FlatRuntime *runtime, int enabled) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    if (!u) return;
    flat_mutex_lock(&u->mutex); u->test_force_would_block = enabled ? 1 : 0;
    flat_mutex_unlock(&u->mutex);
}

void flat_runtime_udp_test_fail_next_send(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    if (!u) return;
    flat_mutex_lock(&u->mutex);
    u->test_fail_send_socket_id = socket_id;
    flat_mutex_unlock(&u->mutex);
}

void flat_runtime_udp_test_resolver_candidates(FlatRuntime *runtime,
                                               const char *first, const char *second) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    size_t first_len, second_len;
    if (!u || !first || !second) return;
    first_len = strlen(first);
    second_len = strlen(second);
    if (!first_len || !second_len || first_len >= sizeof u->test_resolver_candidates[0] ||
        second_len >= sizeof u->test_resolver_candidates[1]) return;
    flat_mutex_lock(&u->mutex);
    memcpy(u->test_resolver_candidates[0], first, first_len + 1);
    memcpy(u->test_resolver_candidates[1], second, second_len + 1);
    u->test_resolver_candidate_count = 2;
    flat_mutex_unlock(&u->mutex);
}

void flat_runtime_udp_test_resolver_hold(FlatRuntime *runtime, int enabled) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    if (!u) return;
    flat_mutex_lock(&u->mutex);
    u->test_resolver_hold = enabled != 0;
    (void)flat_cond_broadcast(&u->resolver_cond);
    flat_mutex_unlock(&u->mutex);
}

int flat_runtime_udp_test_resolver_wait_active(FlatRuntime *runtime, unsigned wanted, unsigned timeout_ms) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    unsigned elapsed = 0;
    if (!u) return -1;
    flat_mutex_lock(&u->mutex);
    while ((wanted ? u->test_resolver_active < wanted : u->test_resolver_active != 0) && elapsed < timeout_ms) {
        flat_mutex_unlock(&u->mutex);
#ifdef _WIN32
        Sleep(1);
#else
        { struct timespec ts; ts.tv_sec = 0; ts.tv_nsec = 1000000L; nanosleep(&ts, NULL); }
#endif
        elapsed++;
        flat_mutex_lock(&u->mutex);
    }
    { int ok = wanted ? u->test_resolver_active >= wanted : u->test_resolver_active == 0; flat_mutex_unlock(&u->mutex); return ok ? 0 : -1; }
}

int flat_runtime_udp_test_resolver_queued(FlatRuntime *runtime) {
    FlatRuntimeUdp *u = flat_runtime_udp_get(runtime);
    int count;
    if (!u) return -1;
    flat_mutex_lock(&u->mutex); count = (int)u->resolver_queued; flat_mutex_unlock(&u->mutex);
    return count;
}

