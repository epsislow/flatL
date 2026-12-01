#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <arpa/inet.h>
#endif
#include "flat_tunnel_resolver.h"
#include "flat_sync.h"
#include "flat_time.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define RESOLVER_HOST_MAX 253u
#define RESOLVER_TIMEOUT_MAX_MS 300000u

typedef struct ResolveJob {
    struct ResolveJob *next;
    struct ResolveJob *active_next;
    uint64_t id;
    uint64_t deadline_ms;
    uint16_t port;
    char *host;
    int cancelled;
    int active;
    FlatTunnelResolveResult result;
} ResolveJob;

struct FlatTunnelResolver {
    FlatMutex mutex;
    FlatCond cond;
    FlatThread threads[4];
    unsigned thread_count;
    unsigned worker_count;
    size_t max_pending;
    size_t max_addresses;
    FlatTunnelResolverSocketType socket_type;
    size_t pending;
    uint64_t next_id;
    int stopping;
    const FlatTunnelDestinationPolicy *policy;
    ResolveJob *queue_head, *queue_tail;
    ResolveJob *active_head;
    ResolveJob *done_head, *done_tail;
};

static void resolver_error(char *out, size_t cap, const char *message) {
    if (out && cap) snprintf(out, cap, "%s", message);
}

static void job_free(ResolveJob *job) {
    if (!job) return;
    free(job->host);
    free(job);
}

static int resolve_one(const struct addrinfo *ai, uint16_t port, FlatTcpAddress *out) {
    memset(out, 0, sizeof *out);
    out->port = port;
    if (ai->ai_family == AF_INET) {
        const struct sockaddr_in *v4 = (const struct sockaddr_in *)ai->ai_addr;
        out->family = 4;
        memcpy(out->address, &v4->sin_addr, 4);
        return 0;
    }
    if (ai->ai_family == AF_INET6) {
        const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)ai->ai_addr;
        /* FlatTcpAddress has no scope-id field; never return a scoped IPv6
         * address that a later connector could accidentally use incorrectly. */
        if (v6->sin6_scope_id != 0) return -1;
        out->family = 6;
        memcpy(out->address, &v6->sin6_addr, 16);
        return 0;
    }
    return -1;
}

static int same_address(const FlatTcpAddress *a, const FlatTcpAddress *b) {
    size_t n;
    if (a->family != b->family || a->port != b->port) return 0;
    n = a->family == 4 ? 4u : 16u;
    return memcmp(a->address, b->address, n) == 0;
}

static void *resolver_worker(void *opaque) {
    FlatTunnelResolver *r = (FlatTunnelResolver *)opaque;
    for (;;) {
        ResolveJob *job;
        struct addrinfo hints, *list = NULL, *ai;
        char service[8];
        int gai;
        size_t count = 0;
        int cancelled_before_resolve = 0;
        if (flat_mutex_lock(&r->mutex) != 0) return NULL;
        while (!r->stopping && !r->queue_head)
            if (flat_cond_wait(&r->cond, &r->mutex) != 0) {
                r->stopping = 1;
                break;
            }
        if (r->stopping) {
            flat_mutex_unlock(&r->mutex);
            return NULL;
        }
        job = r->queue_head;
        r->queue_head = job->next;
        if (!r->queue_head) r->queue_tail = NULL;
        job->next = NULL;
        job->active = 1;
        job->active_next = r->active_head;
        r->active_head = job;
        cancelled_before_resolve = job->cancelled;
        flat_mutex_unlock(&r->mutex);

        memset(&job->result, 0, sizeof job->result);
        job->result.request_id = job->id;
        if (cancelled_before_resolve) {
            job->result.status = FLAT_TUNNEL_RESOLVE_CANCELLED;
        } else if (flat_time_monotonic_ms() >= (double)job->deadline_ms) {
            job->result.status = FLAT_TUNNEL_RESOLVE_TIMEOUT;
        } else {
            memset(&hints, 0, sizeof hints);
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = r->socket_type == FLAT_TUNNEL_RESOLVER_DATAGRAM ? SOCK_DGRAM : SOCK_STREAM;
            hints.ai_protocol = r->socket_type == FLAT_TUNNEL_RESOLVER_DATAGRAM ? IPPROTO_UDP : IPPROTO_TCP;
            (void)snprintf(service, sizeof service, "%u", (unsigned)job->port);
            gai = getaddrinfo(job->host, service, &hints, &list);
            if (gai != 0 || !list) {
                job->result.status = FLAT_TUNNEL_RESOLVE_NOT_FOUND;
            } else {
                int policy_denied = 0;
                for (ai = list; ai; ai = ai->ai_next) {
                    FlatTcpAddress address;
                    size_t i;
                    int duplicate = 0;
                    if (resolve_one(ai, job->port, &address) != 0) continue;
                    if (!flat_tunnel_destination_policy_check_address(r->policy, &address)) { policy_denied = 1; break; }
                    for (i = 0; i < count; ++i)
                        if (same_address(&job->result.addresses[i], &address)) { duplicate = 1; break; }
                    if (!duplicate) {
                        if (count >= r->max_addresses) { policy_denied = 1; break; }
                        job->result.addresses[count++] = address;
                    }
                }
                job->result.address_count = policy_denied ? 0 : count;
                job->result.status = policy_denied ? FLAT_TUNNEL_RESOLVE_POLICY_DENIED :
                    (count ? FLAT_TUNNEL_RESOLVE_OK : FLAT_TUNNEL_RESOLVE_NOT_FOUND);
            }
            if (list) freeaddrinfo(list);
            if (flat_time_monotonic_ms() >= (double)job->deadline_ms)
                job->result.status = FLAT_TUNNEL_RESOLVE_TIMEOUT;
        }
        if (flat_mutex_lock(&r->mutex) != 0) { job_free(job); return NULL; }
        job->active = 0;
        {
            ResolveJob **active_link = &r->active_head;
            while (*active_link && *active_link != job) active_link = &(*active_link)->active_next;
            if (*active_link == job) *active_link = job->active_next;
            job->active_next = NULL;
        }
        if (job->cancelled || r->stopping) {
            if (r->pending) r->pending--;
            flat_mutex_unlock(&r->mutex);
            job_free(job);
            continue;
        }
        if (r->done_tail) r->done_tail->next = job;
        else r->done_head = job;
        r->done_tail = job;
        flat_mutex_unlock(&r->mutex);
    }
}

FlatTunnelResolver *flat_tunnel_resolver_create(const FlatTunnelResolverConfig *cfg,
                                                 char *error, size_t error_capacity) {
    FlatTunnelResolver *r;
    unsigned i;
    if (!cfg || !cfg->policy || cfg->worker_count < 1 || cfg->worker_count > 4 ||
        !cfg->max_pending || cfg->max_pending > 1024 ||
        !cfg->max_addresses || cfg->max_addresses > 16 ||
        (cfg->socket_type != FLAT_TUNNEL_RESOLVER_STREAM &&
         cfg->socket_type != FLAT_TUNNEL_RESOLVER_DATAGRAM)) {
        resolver_error(error, error_capacity, "invalid resolver configuration");
        return NULL;
    }
    if (!flat_threads_supported()) {
        resolver_error(error, error_capacity, "resolver workers are unavailable on this platform");
        return NULL;
    }
    r = (FlatTunnelResolver *)calloc(1, sizeof *r);
    if (!r) { resolver_error(error,error_capacity,"out of memory"); return NULL; }
    if (flat_mutex_init(&r->mutex) != 0) { free(r); return NULL; }
    if (flat_cond_init(&r->cond) != 0) { flat_mutex_destroy(&r->mutex); free(r); return NULL; }
    if (flat_tcp_platform_init() != 0) { flat_cond_destroy(&r->cond); flat_mutex_destroy(&r->mutex); free(r); resolver_error(error,error_capacity,"TCP platform initialization failed"); return NULL; }
    r->worker_count = cfg->worker_count;
    r->max_pending = cfg->max_pending;
    r->max_addresses = cfg->max_addresses;
    r->socket_type = cfg->socket_type;
    r->policy = cfg->policy;
    r->next_id = 1;
    for (i = 0; i < r->worker_count; ++i) {
        if (flat_thread_create(&r->threads[i], resolver_worker, r) != 0) {
            r->stopping = 1;
            flat_cond_broadcast(&r->cond);
            while (r->thread_count) flat_thread_join(&r->threads[--r->thread_count]);
            (void)flat_tcp_platform_cleanup();
            flat_cond_destroy(&r->cond); flat_mutex_destroy(&r->mutex); free(r);
            resolver_error(error,error_capacity,"unable to start resolver worker");
            return NULL;
        }
        r->thread_count++;
    }
    if (error && error_capacity) error[0] = '\0';
    return r;
}

int flat_tunnel_resolver_submit(FlatTunnelResolver *r, const char *host, uint16_t port,
                                uint32_t timeout_ms, uint64_t *out_id) {
    ResolveJob *job;
    size_t length;
    uint64_t id;
    if (out_id) *out_id = 0;
    if (!r || !host || !*host || !port || !out_id || timeout_ms < 1 ||
        timeout_ms > RESOLVER_TIMEOUT_MAX_MS) return -1;
    length = strlen(host);
    if (!length || length > RESOLVER_HOST_MAX ||
        !flat_tunnel_destination_policy_check_host(r->policy,
            (const unsigned char *)host, length, port)) return -1;
    job = (ResolveJob *)calloc(1, sizeof *job);
    if (!job || !(job->host = (char *)malloc(length + 1))) { job_free(job); return -1; }
    memcpy(job->host, host, length + 1);
    job->port = port;
    job->deadline_ms = (uint64_t)(flat_time_monotonic_ms() + timeout_ms);
    if (flat_mutex_lock(&r->mutex) != 0) { job_free(job); return -1; }
    if (r->stopping || r->pending >= r->max_pending || !r->next_id) {
        flat_mutex_unlock(&r->mutex); job_free(job); return 1;
    }
    id = r->next_id++;
    job->id = id;
    if (r->queue_tail) r->queue_tail->next = job;
    else r->queue_head = job;
    r->queue_tail = job;
    r->pending++;
    *out_id = id;
    (void)flat_cond_signal(&r->cond);
    flat_mutex_unlock(&r->mutex);
    return 0;
}

int flat_tunnel_resolver_cancel(FlatTunnelResolver *r, uint64_t id) {
    ResolveJob *job;
    if (!r || !id || flat_mutex_lock(&r->mutex) != 0) return -1;
    for (job = r->queue_head; job; job = job->next)
        if (job->id == id) { job->cancelled = 1; flat_mutex_unlock(&r->mutex); return 0; }
    for (job = r->done_head; job; job = job->next)
        if (job->id == id) { job->cancelled = 1; flat_mutex_unlock(&r->mutex); return 0; }
    /* Active requests are marked and discarded when getaddrinfo returns. */
    for (job = r->active_head; job; job = job->active_next)
        if (job->id == id) { job->cancelled = 1; flat_mutex_unlock(&r->mutex); return 0; }
    flat_mutex_unlock(&r->mutex);
    return 1;
}

size_t flat_tunnel_resolver_poll(FlatTunnelResolver *r, size_t max_completions,
                                 FlatTunnelResolverCompletion completion, void *context) {
    size_t delivered = 0;
    if (!r || !completion || !max_completions || flat_mutex_lock(&r->mutex) != 0) return 0;
    while (r->done_head && delivered < max_completions) {
        ResolveJob *job = r->done_head;
        r->done_head = job->next;
        if (!r->done_head) r->done_tail = NULL;
        if (r->pending) r->pending--;
        flat_mutex_unlock(&r->mutex);
        if (!job->cancelled) { completion(context, &job->result); delivered++; }
        job_free(job);
        if (flat_mutex_lock(&r->mutex) != 0) return delivered;
    }
    flat_mutex_unlock(&r->mutex);
    return delivered;
}

size_t flat_tunnel_resolver_pending(const FlatTunnelResolver *resolver) {
    FlatTunnelResolver *r = (FlatTunnelResolver *)resolver;
    size_t pending = 0;
    if (r && flat_mutex_lock(&r->mutex) == 0) {
        pending = r->pending;
        flat_mutex_unlock(&r->mutex);
    }
    return pending;
}

void flat_tunnel_resolver_destroy(FlatTunnelResolver *r) {
    ResolveJob *job;
    if (!r) return;
    if (flat_mutex_lock(&r->mutex) == 0) {
        r->stopping = 1;
        flat_cond_broadcast(&r->cond);
        flat_mutex_unlock(&r->mutex);
    }
    while (r->thread_count) (void)flat_thread_join(&r->threads[--r->thread_count]);
    while ((job = r->queue_head) != NULL) { r->queue_head = job->next; job_free(job); }
    while ((job = r->done_head) != NULL) { r->done_head = job->next; job_free(job); }
    (void)flat_tcp_platform_cleanup();
    flat_cond_destroy(&r->cond);
    flat_mutex_destroy(&r->mutex);
    free(r);
}
