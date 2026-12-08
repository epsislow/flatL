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
#include "flat_time.h"
#include "flat_value.h"
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
#include "flat_tls_stream.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <limits.h>
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#endif

#define TCP_PEER_TOKEN (UINT64_C(1) << 63)
#define TCP_ID_MAX UINT64_C(9007199254740991)
#define TCP_ACCEPT_BATCH 32u
#define TCP_READ_CHUNK 16384u
#define TCP_PEER_QUEUE_MAX (1024u * 1024u)
#define TCP_RUNTIME_QUEUE_MAX (16u * 1024u * 1024u)
#define TCP_RESOLVER_WORKERS 2u
#define TCP_RESOLVER_QUEUE_MAX 32u
#define TCP_HOST_MAX 253u
#define TCP_CONNECT_TIMEOUT_MAX_MS 300000u
#define TCP_CONNECT_TIMER_INTERVAL_MS 10u
#define TCP_RESOLVER_ADDRESS_MAX 16u

typedef struct TcpListener {
    uint64_t id, source_id;
    FlatTcpDescriptor descriptor;
    uint16_t bound_port;
    int active;
    void *policy;
    void *(*clone_policy)(const void *);
    void (*release_policy)(void *);
    struct TcpListener *next;
} TcpListener;

typedef struct TcpPeer {
    uint64_t id, source_id, listener_id;
    FlatTcpDescriptor descriptor;
    void *policy;
    void (*release_policy)(void *);
    void *(*clone_policy)(const void *);
    void *attachment;
    void (*release_attachment)(void *);
    FlatTcpAddress remote_address, local_address;
    int events_published;
    int tls_transport;
    int tls_handshake_pending;
    int tls_shutdown_started;
    int tls_tcp_write_shutdown;
    int tls_eof_published;
    FlatTcpBuffer *output;
    FlatTcpBuffer *tls_plain_output;
    size_t tls_plain_queued_bytes;
    unsigned char *tls_pending_cipher_input;
    size_t tls_pending_cipher_length;
    int tls_cipher_paused;
    size_t queued_bytes;
    int read_eof, write_closing, registered, read_paused, closed, connecting, resolving;
    uint64_t connect_deadline_ms;
    FlatTcpAddress *resolved_addresses;
    size_t resolved_address_count, next_address_index;
    unsigned char *pending_receive;
    size_t pending_receive_length;
    struct TcpPeer *next;
} TcpPeer;

typedef struct TcpResolveJob {
    uint64_t peer_id;
    uint16_t port;
    char *host;
    struct TcpResolveJob *next;
} TcpResolveJob;

struct FlatRuntimeTcp {
    FlatRuntime *runtime;
    FlatMutex mutex;
    FlatCond resolver_cond;
    FlatThread resolver_threads[TCP_RESOLVER_WORKERS];
    FlatThread timer_thread;
    unsigned resolver_thread_count;
    int resolver_started, resolver_stopping;
#ifdef FLAT_RUNTIME_TESTING
    int resolver_test_paused;
    int resolver_test_active_paused;
    unsigned resolver_test_active_count;
    int resolver_test_attach_paused;
    unsigned resolver_test_attach_count;
    int connect_test_event_paused;
    unsigned connect_test_event_count;
    int connect_test_transition_paused;
    unsigned connect_test_transition_count;
#endif
    int timer_started, timer_stopping;
    TcpResolveJob *resolver_head, *resolver_tail;
    size_t resolver_queued;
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
static uint64_t tcp_now_ms(void);
static int tcp_resolver_try_next_locked(FlatRuntimeTcp *tcp, TcpPeer *peer,
                                        int *publish_open);

#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
static void tcp_peer_release_tls_stream(void *stream) {
    flat_tls_stream_destroy((FlatTlsStream *)stream);
}
#endif

static void tcp_peer_free(TcpPeer *peer) {
    if (!peer) return;
    if (peer->descriptor != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(peer->descriptor);
    if (peer->output) flat_tcp_buffer_destroy(peer->output);
    if (peer->tls_plain_output) flat_tcp_buffer_destroy(peer->tls_plain_output);
    if (peer->attachment && peer->release_attachment)
        peer->release_attachment(peer->attachment);
    if (peer->policy && peer->release_policy) peer->release_policy(peer->policy);
    free(peer->pending_receive);
    free(peer->tls_pending_cipher_input);
    free(peer->resolved_addresses);
    free(peer);
}

#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
/* Encrypt queued application plaintext into the ordinary bounded TCP output
 * queue. Called with tcp->mutex held; all TLS stream operations are nonblocking. */
static int tcp_tls_encrypt_pending_locked(FlatRuntimeTcp *tcp, TcpPeer *peer) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    unsigned char plain[TCP_READ_CHUNK], cipher[TCP_READ_CHUNK];
    if (!stream || !peer->tls_plain_output) return -1;
    for (;;) {
        /* Drain ciphertext already produced by an earlier partial TLS write
         * before asking OpenSSL to accept more plaintext. */
        while (flat_tls_stream_pending_ciphertext(stream)) {
            size_t room = TCP_PEER_QUEUE_MAX - peer->queued_bytes;
            size_t drained = 0;
            if (!room) return 1;
            if (flat_tls_stream_drain(stream, cipher,
                    room < sizeof cipher ? room : sizeof cipher, &drained) != 0)
                return -1;
            if (!drained) break;
            if (flat_tcp_buffer_append(peer->output, cipher, drained) != 0) return 1;
            peer->queued_bytes += drained;
            tcp->queued_bytes += drained;
        }
        if (!peer->tls_plain_queued_bytes) break;
        {
            size_t pending = flat_tcp_buffer_peek(peer->tls_plain_output, plain, sizeof plain);
            size_t consumed = 0;
            FlatTlsResult wr;
            if (!pending) return -1;
            wr = flat_tls_stream_write(stream, plain, pending, &consumed);
            if (wr == FLAT_TLS_ERROR) return -1;
            if (consumed) {
                (void)flat_tcp_buffer_read(peer->tls_plain_output, plain, consumed);
                peer->tls_plain_queued_bytes -= consumed;
                if (tcp->queued_bytes >= consumed) tcp->queued_bytes -= consumed;
                else tcp->queued_bytes = 0;
            }
            if (!consumed || wr == FLAT_TLS_WANT_IO) {
                /* A WANT_IO can still have produced ciphertext; the next loop
                 * drains it, then returns if OpenSSL still cannot accept data. */
                if (!consumed) {
                    if (flat_tls_stream_pending_ciphertext(stream)) continue;
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Retry an all-or-nothing ciphertext fragment previously rejected by the
 * bounded TLS input BIO. The buffer remains owned by the peer until feed
 * accepts the complete fragment; no partial retry or duplicate read occurs. */
static int tcp_tls_feed_pending_locked(TcpPeer *peer, FlatTlsStream *stream) {
    int rc;
    if (!peer || !stream) return -1;
    if (!peer->tls_pending_cipher_length) return 0;
    rc = flat_tls_stream_feed(stream, peer->tls_pending_cipher_input,
                              peer->tls_pending_cipher_length);
    if (rc == 1) return 1;
    if (rc < 0) return -1;
    free(peer->tls_pending_cipher_input);
    peer->tls_pending_cipher_input = NULL;
    peer->tls_pending_cipher_length = 0;
    peer->tls_cipher_paused = 0;
    return 0;
}

static int tcp_tls_hold_cipher_locked(TcpPeer *peer, const void *input, size_t length) {
    if (!peer || (!input && length) || !length || length > TCP_READ_CHUNK ||
        peer->tls_pending_cipher_input) return -1;
    peer->tls_pending_cipher_input = (unsigned char *)malloc(length);
    if (!peer->tls_pending_cipher_input) return -1;
    memcpy(peer->tls_pending_cipher_input, input, length);
    peer->tls_pending_cipher_length = length;
    peer->tls_cipher_paused = 1;
    return 0;
}

/* Deliver decrypted application bytes to the existing receive event broker.
 * If the broker applies backpressure, retain the exact plaintext fragment and
 * pause socket reads until event consumption resumes the peer. */
static int tcp_tls_publish_plain_locked(FlatRuntimeTcp *tcp, TcpPeer *peer) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    unsigned char plain[TCP_READ_CHUNK];
    if (!stream) return -1;
    while (flat_tls_stream_pending_plaintext(stream)) {
        size_t got = 0;
        int rc;
        if (flat_tls_stream_read(stream, plain, sizeof plain, &got) != 0 || !got)
            return -1;
        rc = tcp_publish_receive(tcp, peer->source_id, plain, got, 0);
        if (rc == -2) {
            peer->pending_receive = (unsigned char *)malloc(got);
            if (!peer->pending_receive) return -1;
            memcpy(peer->pending_receive, plain, got);
            peer->pending_receive_length = got;
            peer->read_paused = 1;
            if (peer->registered) {
                unsigned wanted = peer->queued_bytes ? FLAT_IO_EVENT_WRITE : 0u;
                if (wanted) {
                    if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                            wanted, TCP_PEER_TOKEN | peer->id) != 0) return -1;
                } else {
                    if (flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor) != 0)
                        return -1;
                    peer->registered = 0;
                }
            }
            return 1;
        }
        if (rc < 0) return -1;
    }
    return 0;
}

/* TLS EOF is visible to the application only after close_notify has been
 * authenticated and every buffered plaintext fragment has been published. */
static int tcp_tls_publish_eof_locked(FlatRuntimeTcp *tcp, TcpPeer *peer) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    if (!stream || peer->tls_eof_published || peer->read_paused ||
        peer->pending_receive || flat_tls_stream_pending_plaintext(stream) ||
        !flat_tls_stream_peer_closed(stream))
        return 0;
    peer->read_eof = 1;
    if (tcp_publish_receive(tcp, peer->source_id, NULL, 0, 1) < 0) return -1;
    peer->tls_eof_published = 1;
    peer->read_eof = 1;
    return 0;
}

/* A WAIT subscriber may consume one fragment while additional plaintext is
 * already buffered inside the TLS stream. Resume the TLS record pump after
 * that fragment is accepted; otherwise the remainder would stay stranded
 * forever because no further socket READ is guaranteed. */
static int tcp_tls_resume_plain_locked(FlatRuntimeTcp *tcp, TcpPeer *peer) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    unsigned pass;
    if (!stream) return -1;
    for (pass = 0; pass < 8; ++pass) {
        FlatTlsResult result = flat_tls_stream_pump(stream);
        int rc, feed_rc;
        if (result == FLAT_TLS_ERROR) return -1;
        feed_rc = tcp_tls_feed_pending_locked(peer, stream);
        if (feed_rc < 0) return -1;
        if (feed_rc == 0) {
            result = flat_tls_stream_pump(stream);
            if (result == FLAT_TLS_ERROR) return -1;
        }
        rc = tcp_tls_publish_plain_locked(tcp, peer);
        if (rc != 0) return rc;
        if (tcp_tls_publish_eof_locked(tcp, peer) != 0) return -1;
        if (flat_tls_stream_pending_plaintext(stream) == 0 &&
            result != FLAT_TLS_WANT_IO) return 0;
    }
    /* Bounded work per event-consumed notification; remaining TLS-buffered
     * data will be resumed by the next scheduler consumption notification. */
    return (flat_tls_stream_pending_plaintext(stream) ||
            peer->tls_pending_cipher_length) ? 1 : 0;
}

static int tcp_tls_application_io_locked(FlatRuntimeTcp *tcp, TcpPeer *peer,
                                         unsigned events) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    unsigned char input[TCP_READ_CHUNK], output[TCP_READ_CHUNK];
    long n;
    if (!stream || !peer->events_published) return -1;
    if (events & FLAT_IO_EVENT_ERROR) return -1;
    /* Pump first to release any ciphertext already accepted by OpenSSL, then
     * retry the retained fragment before reading another socket chunk. */
    if (flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
    {
        int feed_rc = tcp_tls_feed_pending_locked(peer, stream);
        if (feed_rc < 0) return -1;
        if (flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
    }
    if ((events & (FLAT_IO_EVENT_READ | FLAT_IO_EVENT_HANGUP)) &&
        !peer->read_paused && !peer->tls_cipher_paused && !peer->read_eof) {
        n = flat_tcp_socket_read(peer->descriptor, input, sizeof input);
        if (n == FLAT_TCP_IO_EOF) {
            if (flat_tls_stream_feed_eof(stream) != 0) return -1;
            peer->read_eof = 1;
            if (flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
        } else if (n == FLAT_TCP_IO_ERROR) return -1;
        else if (n == FLAT_TCP_IO_WOULD_BLOCK &&
                 (events & FLAT_IO_EVENT_HANGUP)) {
            if (flat_tls_stream_feed_eof(stream) != 0) return -1;
            peer->read_eof = 1;
            if (flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
        } else if (n > 0) {
            int feed_rc = flat_tls_stream_feed(stream, input, (size_t)n);
            if (feed_rc < 0) return -1;
            if (feed_rc == 1 && tcp_tls_hold_cipher_locked(peer, input, (size_t)n) != 0)
                return -1;
            if (flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
            feed_rc = tcp_tls_feed_pending_locked(peer, stream);
            if (feed_rc < 0) return -1;
            if (feed_rc == 0 && flat_tls_stream_pump(stream) == FLAT_TLS_ERROR) return -1;
            if (tcp_tls_publish_plain_locked(tcp, peer) < 0) return -1;
        }
    }
    if (flat_tls_stream_peer_closed(stream)) peer->read_eof = 1;
    if (tcp_tls_publish_eof_locked(tcp, peer) != 0) return -1;
    if ((events & FLAT_IO_EVENT_WRITE) || peer->queued_bytes) {
        while (peer->queued_bytes) {
            size_t pending = flat_tcp_buffer_peek(peer->output, output, sizeof output);
            long written = pending ? flat_tcp_socket_write(peer->descriptor, output, pending) : 0;
            if (written == FLAT_TCP_IO_WOULD_BLOCK) break;
            if (written <= 0) return -1;
            (void)flat_tcp_buffer_read(peer->output, output, (size_t)written);
            peer->queued_bytes -= (size_t)written;
            if (tcp->queued_bytes >= (size_t)written) tcp->queued_bytes -= (size_t)written;
            else tcp->queued_bytes = 0;
        }
    }
    if (tcp_tls_encrypt_pending_locked(tcp, peer) < 0) return -1;
    /* Preserve ordering: all application records must leave the TCP queue
     * before close_notify is generated and appended. */
    if (peer->write_closing && !peer->tls_shutdown_started &&
        !peer->tls_plain_queued_bytes && !peer->queued_bytes &&
        !flat_tls_stream_pending_ciphertext(stream)) {
        FlatTlsResult shutdown_result = flat_tls_stream_shutdown(stream);
        if (shutdown_result == FLAT_TLS_ERROR) return -1;
        peer->tls_shutdown_started = 1;
        if (tcp_tls_encrypt_pending_locked(tcp, peer) < 0) return -1;
    }
    if (peer->write_closing && peer->tls_shutdown_started &&
        !peer->tls_tcp_write_shutdown && !peer->queued_bytes &&
        !flat_tls_stream_pending_ciphertext(stream)) {
        if (flat_tcp_socket_shutdown_write(peer->descriptor) != 0) return -1;
        peer->tls_tcp_write_shutdown = 1;
    }
    if (tcp_tls_publish_eof_locked(tcp, peer) != 0) return -1;
    {
        unsigned wanted = (!peer->read_eof && !peer->read_paused &&
                           !peer->tls_cipher_paused ? FLAT_IO_EVENT_READ : 0u) |
                          ((peer->queued_bytes ||
                            (peer->write_closing && !peer->tls_shutdown_started))
                               ? FLAT_IO_EVENT_WRITE : 0u);
        if (!wanted) {
            if (peer->registered) {
                if (flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor) != 0)
                    return -1;
                peer->registered = 0;
            }
        } else if (peer->registered) {
            if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                    wanted, TCP_PEER_TOKEN | peer->id) != 0) return -1;
        } else {
            if (flat_io_service_add(tcp->service, (intptr_t)peer->descriptor,
                    wanted, TCP_PEER_TOKEN | peer->id) != 0) return -1;
            peer->registered = 1;
        }
    }
    return 0;
}

/* Nonblocking TLS handshake socket pump. Called with tcp->mutex held. */
static int tcp_tls_handshake_io_locked(FlatRuntimeTcp *tcp, TcpPeer *peer,
                                       unsigned events) {
    FlatTlsStream *stream = (FlatTlsStream *)peer->attachment;
    unsigned char input[TCP_READ_CHUNK], output[TCP_READ_CHUNK];
    long n;
    FlatTlsResult pump_result;
    if (!stream || !peer->tls_transport || !peer->tls_handshake_pending) return -1;

    if (events & (FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP)) return -1;
    if (events & FLAT_IO_EVENT_READ) {
        n = flat_tcp_socket_read(peer->descriptor, input, sizeof input);
        if (n == FLAT_TCP_IO_EOF || n == FLAT_TCP_IO_ERROR) return -1;
        if (n > 0) {
            int feed_rc = flat_tls_stream_feed(stream, input, (size_t)n);
            if (feed_rc < 0) return -1;
            if (feed_rc == 1 && tcp_tls_hold_cipher_locked(peer, input, (size_t)n) != 0)
                return -1;
        }
    }

    pump_result = flat_tls_stream_pump(stream);
    if (pump_result == FLAT_TLS_ERROR) return -1;
    {
        int feed_rc = tcp_tls_feed_pending_locked(peer, stream);
        if (feed_rc < 0) return -1;
        if (feed_rc == 0) {
            pump_result = flat_tls_stream_pump(stream);
            if (pump_result == FLAT_TLS_ERROR) return -1;
        }
    }

    while (flat_tls_stream_pending_ciphertext(stream)) {
        size_t drained = 0;
        size_t room = TCP_PEER_QUEUE_MAX - peer->queued_bytes;
        if (!room || flat_tls_stream_drain(stream, output,
                room < sizeof output ? room : sizeof output, &drained) != 0)
            return -1;
        if (!drained) break;
        if (flat_tcp_buffer_append(peer->output, output, drained) != 0) return -1;
        peer->queued_bytes += drained;
        tcp->queued_bytes += drained;
    }

    if ((events & FLAT_IO_EVENT_WRITE) || peer->queued_bytes) {
        while (peer->queued_bytes) {
            unsigned char chunk[TCP_READ_CHUNK];
            size_t pending = flat_tcp_buffer_peek(peer->output, chunk, sizeof chunk);
            long written = pending ? flat_tcp_socket_write(peer->descriptor, chunk, pending) : 0;
            if (written == FLAT_TCP_IO_WOULD_BLOCK) break;
            if (written <= 0) return -1;
            (void)flat_tcp_buffer_read(peer->output, chunk, (size_t)written);
            peer->queued_bytes -= (size_t)written;
            if (tcp->queued_bytes >= (size_t)written) tcp->queued_bytes -= (size_t)written;
            else tcp->queued_bytes = 0;
        }
    }

    if (flat_tls_stream_state(stream) == FLAT_TLS_STATE_OPEN &&
        flat_tls_stream_pending_ciphertext(stream) == 0 && peer->queued_bytes == 0) {
        /* Handshake is complete and its final flight reached the socket. The
         * application record path is now active, so publish the ordinary TCP
         * connection/open events with plaintext-only semantics. */
        peer->tls_handshake_pending = 0;
        if (peer->listener_id) {
            TcpListener *listener = tcp_find_listener(tcp, peer->listener_id);
            if (!listener || tcp_publish_connection(tcp, listener->source_id,
                    peer->listener_id, peer->id, peer->source_id,
                    &peer->remote_address, &peer->local_address) < 0)
                return -1;
        }
        if (tcp_publish_simple(tcp, peer->source_id, FLAT_SOCKET_EVENT_OPEN) < 0)
            return -1;
        peer->events_published = 1;
        if (peer->registered && flat_io_service_modify(tcp->service,
                (intptr_t)peer->descriptor, FLAT_IO_EVENT_READ,
                TCP_PEER_TOKEN | peer->id) != 0) return -1;
        return 1;
    }

    {
        unsigned wanted = (!peer->tls_cipher_paused ? FLAT_IO_EVENT_READ : 0u) |
            (peer->queued_bytes ? FLAT_IO_EVENT_WRITE : 0u);
        if (!wanted) {
            if (peer->registered) {
                if (flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor) != 0)
                    return -1;
                peer->registered = 0;
            }
        } else if (peer->registered) {
            if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                    wanted, TCP_PEER_TOKEN | peer->id) != 0) return -1;
        } else {
            if (flat_io_service_add(tcp->service, (intptr_t)peer->descriptor,
                    wanted, TCP_PEER_TOKEN | peer->id) != 0) return -1;
            peer->registered = 1;
        }
    }
    return 0;
}
#endif

static void tcp_io_callback(void *context, const FlatIoEvent *event) {
    FlatRuntimeTcp *tcp = (FlatRuntimeTcp *)context;
    if (!tcp || !event || !event->token) return;
#ifdef FLAT_RUNTIME_TESTING
    /* Hold a completed nonblocking connect notification before normal peer
     * processing. The condition wait releases tcp->mutex, allowing a test to
     * race tcpClose() against the completion callback without OS timing luck. */
    if ((event->token & TCP_PEER_TOKEN) &&
        (event->events & (FLAT_IO_EVENT_WRITE | FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP))) {
        uint64_t test_peer_id = event->token & ~TCP_PEER_TOKEN;
        if (flat_mutex_lock(&tcp->mutex) == 0) {
            TcpPeer *test_peer = tcp_find_peer(tcp, test_peer_id);
            if (test_peer && test_peer->connecting && tcp->connect_test_event_paused) {
                tcp->connect_test_event_count++;
                (void)flat_cond_broadcast(&tcp->resolver_cond);
                while (!tcp->destroying && tcp->connect_test_event_paused) {
                    if (flat_cond_wait(&tcp->resolver_cond, &tcp->mutex) != 0) break;
                }
                if (tcp->connect_test_event_count) tcp->connect_test_event_count--;
                (void)flat_cond_broadcast(&tcp->resolver_cond);
            }
            flat_mutex_unlock(&tcp->mutex);
        }
    }
#endif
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
            peer->remote_address = remote; peer->local_address = local;
            if (listener->policy) {
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
                FlatTlsStream *tls_stream;
                peer->policy = listener->clone_policy ? listener->clone_policy(listener->policy) : NULL;
                if (!peer->policy) {
                    flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer);
                    (void)flat_tcp_socket_close(fd); continue;
                }
                peer->clone_policy = listener->clone_policy;
                peer->release_policy = listener->release_policy;
                /* Snapshot and instantiate the server TLS stream before the
                 * peer can become visible to any I/O callback. */
                tls_stream = flat_tls_stream_create((FlatTlsContext *)peer->policy,
                        FLAT_TLS_SERVER, NULL, 32768u, 32768u);
                if (!tls_stream) {
                    flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer);
                    (void)flat_tcp_socket_close(fd); continue;
                }
                peer->attachment = tls_stream;
                peer->release_attachment = tcp_peer_release_tls_stream;
                peer->tls_plain_output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX);
                if (!peer->tls_plain_output) {
                    flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer);
                    (void)flat_tcp_socket_close(fd); continue;
                }
                peer->tls_transport = 1;
                peer->tls_handshake_pending = 1;
#else
                flat_mutex_unlock(&tcp->mutex);
                tcp_peer_free(peer);
                (void)flat_tcp_socket_close(fd);
                continue;
#endif
            }
            if (flat_tcp_socket_get_local_address(fd, &local) != 0) {
                flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer); continue;
            }
            peer->next = tcp->peers; tcp->peers = peer; tcp->peer_count++;
            /* Both transports use the existing I/O service. TLS peers enter
             * the TLS-only branch in tcp_io_callback; raw peers retain the
             * legacy plaintext path. */
            if (flat_io_service_add(tcp->service, (intptr_t)fd, FLAT_IO_EVENT_READ,
                                    TCP_PEER_TOKEN | socket_id) != 0) {
                tcp_peer_unlink_locked(tcp, peer);
                flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer); continue;
            }
            peer->registered = 1;
            {
                /* A listener with an immutable transport policy (TLS, etc.) is
                 * not application-visible until its transport has authenticated
                 * and completed its own setup. Raw TCP keeps the legacy path. */
                uint64_t listener_source = listener->source_id;
                if (!peer->policy) {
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
                    peer->events_published = 1;
                }
                flat_mutex_unlock(&tcp->mutex);
            }
        }
        return;
    }
    {
        uint64_t peer_id = event->token & ~TCP_PEER_TOKEN;
        /* Scheduler notification runs before transport processing and without
         * the TCP registry mutex held. */
        (void)flat_runtime_tcp_notify_io(tcp->runtime, peer_id, event->events);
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
            if (peer->tls_transport) {
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
                if (peer->connecting && (event->events & (FLAT_IO_EVENT_WRITE |
                        FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP))) {
                    int connect_error = 0;
                    if (flat_tcp_socket_get_error(peer->descriptor, &connect_error) != 0 ||
                        connect_error != 0) {
                        int next_open = 0;
                        (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                        (void)flat_tcp_socket_close(peer->descriptor);
                        peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
                        peer->registered = 0;
                        peer->connecting = 0;
#ifdef FLAT_RUNTIME_TESTING
                        /* Deterministically expose the boundary between a failed
                         * TLS candidate and the next candidate. The condition wait
                         * releases the registry mutex so tcpClose() can win. */
                        if (peer->next_address_index < peer->resolved_address_count &&
                            tcp->connect_test_transition_paused) {
                            uint64_t transition_peer_id = peer->id;
                            tcp->connect_test_transition_count++;
                            (void)flat_cond_broadcast(&tcp->resolver_cond);
                            while (!tcp->destroying && tcp->connect_test_transition_paused) {
                                if (flat_cond_wait(&tcp->resolver_cond, &tcp->mutex) != 0) break;
                            }
                            if (tcp->connect_test_transition_count)
                                tcp->connect_test_transition_count--;
                            (void)flat_cond_broadcast(&tcp->resolver_cond);
                            peer = tcp_find_peer(tcp, transition_peer_id);
                            if (!peer || peer->closed) {
                                flat_mutex_unlock(&tcp->mutex);
                                return;
                            }
                        }
#endif
                        if (peer->resolved_addresses &&
                            tcp_resolver_try_next_locked(tcp, peer, &next_open) == 0) {
                            flat_mutex_unlock(&tcp->mutex);
                            return;
                        }
                        {
                            int timed_out = peer->connect_deadline_ms &&
                                tcp_now_ms() >= peer->connect_deadline_ms;
                            tcp_peer_unlink_locked(tcp, peer); peer->closed = 1;
                            flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer);
                            (void)tcp_publish_error(tcp, source_id, "tls-connect",
                                    timed_out ? "timeout" : "io",
                                    timed_out ? "TLS TCP connection deadline expired" :
                                                "all TLS TCP address attempts failed");
                        }
                        (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                        return;
                    }
                    peer->connecting = 0;
                    if (flat_tcp_socket_get_local_address(peer->descriptor,
                            &peer->local_address) != 0 ||
                        flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                            FLAT_IO_EVENT_WRITE, TCP_PEER_TOKEN | peer->id) != 0) {
                        (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                        tcp_peer_unlink_locked(tcp, peer); peer->closed = 1;
                        flat_mutex_unlock(&tcp->mutex); tcp_peer_free(peer);
                        (void)tcp_publish_error(tcp, source_id, "tls-connect", "io",
                                                "unable to initialize TLS after TCP connect");
                        (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                        return;
                    }
                }
                if (peer->connecting) { flat_mutex_unlock(&tcp->mutex); return; }
                int tls_rc = peer->tls_handshake_pending
                    ? tcp_tls_handshake_io_locked(tcp, peer, event->events)
                    : tcp_tls_application_io_locked(tcp, peer, event->events);
                if (tls_rc < 0) {
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    tcp_peer_unlink_locked(tcp, peer);
                    peer->closed = 1;
                    flat_mutex_unlock(&tcp->mutex);
                    tcp_peer_free(peer);
                    (void)tcp_publish_error(tcp, source_id, "tls-handshake", "tls",
                                            "TLS handshake or socket I/O failed");
                    (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                    return;
                }
                flat_mutex_unlock(&tcp->mutex);
                return;
#else
                flat_mutex_unlock(&tcp->mutex);
                return;
#endif
            }
            if (peer->connecting &&
                (event->events & (FLAT_IO_EVENT_WRITE | FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP))) {
                int connect_error = 0;
                if (flat_tcp_socket_get_error(peer->descriptor, &connect_error) != 0 ||
                    connect_error != 0) {
                    int next_open = 0;
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    (void)flat_tcp_socket_close(peer->descriptor);
                    peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
                    peer->registered = 0;
                    peer->connecting = 0;
                    if (peer->resolved_addresses &&
                        tcp_resolver_try_next_locked(tcp, peer, &next_open) == 0) {
                        if (next_open)
                            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN);
                        flat_mutex_unlock(&tcp->mutex);
                        return;
                    }
                    {
                        int timed_out = peer->connect_deadline_ms &&
                            tcp_now_ms() >= peer->connect_deadline_ms;
                        tcp_peer_unlink_locked(tcp, peer);
                        peer->closed = 1;
                        flat_mutex_unlock(&tcp->mutex);
                        tcp_peer_free(peer);
                        (void)tcp_publish_error(tcp, source_id, "connect",
                                timed_out ? "timeout" : "io",
                                timed_out ? "TCP connection deadline expired" :
                                            "all resolved TCP addresses failed to connect");
                    }
                    (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                    return;
                }
                peer->connecting = 0;
                if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                                           FLAT_IO_EVENT_READ, TCP_PEER_TOKEN | peer_id) != 0) {
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    tcp_peer_unlink_locked(tcp, peer);
                    peer->closed = 1;
                    flat_mutex_unlock(&tcp->mutex);
                    tcp_peer_free(peer);
                    (void)tcp_publish_error(tcp, source_id, "connect", "io",
                                            "unable to arm TCP reads after connect");
                    (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                    return;
                }
                (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN);
            }
            if (peer->connecting) {
                flat_mutex_unlock(&tcp->mutex);
                return;
            }
            if ((event->events & (FLAT_IO_EVENT_READ | FLAT_IO_EVENT_HANGUP | FLAT_IO_EVENT_ERROR)) && !peer->read_eof)
                n = flat_tcp_socket_read(peer->descriptor, buffer, sizeof buffer);
            if (n > 0) {
                int publish_rc = tcp_publish_receive(tcp, source_id, buffer, (size_t)n, 0);
                if (publish_rc == -2) {
                    unsigned wanted = peer->queued_bytes ? FLAT_IO_EVENT_WRITE : 0u;
                    peer->pending_receive = (unsigned char *)malloc((size_t)n);
                    if (!peer->pending_receive) publish_rc = -1;
                    else {
                        memcpy(peer->pending_receive, buffer, (size_t)n);
                        peer->pending_receive_length = (size_t)n;
                        peer->read_paused = 1;
                        if (peer->registered) {
                            if (wanted) {
                                if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                                        wanted, TCP_PEER_TOKEN | peer_id) != 0) publish_rc = -1;
                            } else {
                                if (flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor) != 0)
                                    publish_rc = -1;
                                else peer->registered = 0;
                            }
                        }
                    }
                    if (publish_rc == -2) {
                        flat_mutex_unlock(&tcp->mutex);
                        return; /* kernel retains remaining stream bytes until consumer drains */
                    }
                }
                if (publish_rc < 0) {
                    (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    tcp_peer_unlink_locked(tcp, peer); peer->closed = 1;
                    flat_mutex_unlock(&tcp->mutex);
                    tcp_peer_free(peer);
                    (void)tcp_publish_error(tcp, source_id, "receive", publish_rc == -3 ? "overflow" : "io",
                                            publish_rc == -3 ? "TCP receive event queue rejected stream bytes" :
                                            "TCP receive event could not be retained; peer closed");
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

static void *tcp_connect_timer_worker(void *opaque);

static uint64_t tcp_now_ms(void) {
    double now = flat_time_monotonic_ms();
    return now > 0.0 ? (uint64_t)now : 0;
}

static void tcp_timer_sleep(void) {
#ifdef _WIN32
    Sleep(TCP_CONNECT_TIMER_INTERVAL_MS);
#else
    struct timespec delay;
    delay.tv_sec = 0;
    delay.tv_nsec = (long)TCP_CONNECT_TIMER_INTERVAL_MS * 1000000L;
    (void)nanosleep(&delay, NULL);
#endif
}

/* Called with tcp->mutex held. */
static int tcp_timer_start_locked(FlatRuntimeTcp *tcp) {
    if (tcp->timer_started) return 0;
    if (!flat_threads_supported()) return -1;
    tcp->timer_stopping = 0;
    if (flat_thread_create(&tcp->timer_thread, tcp_connect_timer_worker, tcp) != 0)
        return -1;
    tcp->timer_started = 1;
    return 0;
}

static void *tcp_connect_timer_worker(void *opaque) {
    FlatRuntimeTcp *tcp = (FlatRuntimeTcp *)opaque;
    for (;;) {
        TcpPeer *expired = NULL;
        uint64_t source_id = 0, now = tcp_now_ms();
        int tls_handshake_expired = 0, tls_connect_expired = 0;
        TcpPeer *peer;
        if (flat_mutex_lock(&tcp->mutex) != 0) return NULL;
        if (tcp->timer_stopping || tcp->destroying) {
            flat_mutex_unlock(&tcp->mutex);
            return NULL;
        }
        if (now) {
            for (peer = tcp->peers; peer; peer = peer->next) {
                if ((peer->resolving || peer->connecting ||
                     (peer->tls_transport && peer->tls_handshake_pending)) &&
                    peer->connect_deadline_ms && now >= peer->connect_deadline_ms) {
                    source_id = peer->source_id;
                    tls_handshake_expired = peer->tls_transport &&
                        peer->tls_handshake_pending && !peer->resolving && !peer->connecting &&
                        peer->descriptor != FLAT_TCP_INVALID_DESCRIPTOR;
                    tls_connect_expired = peer->tls_transport &&
                        (peer->resolving || peer->connecting ||
                         peer->descriptor == FLAT_TCP_INVALID_DESCRIPTOR);
                    if (peer->registered)
                        (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
                    peer->registered = 0;
                    tcp_peer_unlink_locked(tcp, peer);
                    peer->closed = 1;
                    expired = peer;
                    break;
                }
            }
        }
        flat_mutex_unlock(&tcp->mutex);
        if (expired) {
            tcp_peer_free(expired);
            if (tls_handshake_expired)
                (void)tcp_publish_error(tcp, source_id, "tls-handshake", "timeout",
                                        "TLS handshake deadline expired");
            else if (tls_connect_expired)
                (void)tcp_publish_error(tcp, source_id, "tls-connect", "timeout",
                                        "TLS TCP connection deadline expired");
            else
                (void)tcp_publish_error(tcp, source_id, "connect", "timeout",
                                        "TCP connection deadline expired");
            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
        }
        tcp_timer_sleep();
    }
}

static int tcp_resolve_address(const struct addrinfo *ai, uint16_t port,
                               FlatTcpAddress *out) {
    if (!ai || !out) return -1;
    memset(out, 0, sizeof *out);
    if (ai->ai_family == AF_INET && ai->ai_addrlen >= sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *v4 = (const struct sockaddr_in *)ai->ai_addr;
        out->family = 4; out->port = port;
        memcpy(out->address, &v4->sin_addr, 4);
        return 0;
    }
    if (ai->ai_family == AF_INET6 && ai->ai_addrlen >= sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *v6 = (const struct sockaddr_in6 *)ai->ai_addr;
        out->family = 6; out->port = port;
        memcpy(out->address, &v6->sin6_addr, 16);
        return 0;
    }
    return -1;
}

/* Called with tcp->mutex held. The resolver thread only attaches a descriptor
 * after re-checking the peer ID, so tcpClose() safely cancels in-flight DNS. */
static int tcp_resolver_attach_locked(FlatRuntimeTcp *tcp, TcpPeer *peer,
                                      const FlatTcpAddress *address,
                                      int *publish_open) {
    FlatTcpDescriptor descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpAddress local;
    int connect_rc;
    *publish_open = 0;
    if (flat_tcp_socket_create_for_address(address, &descriptor) != 0) return -1;
    connect_rc = flat_tcp_socket_connect(descriptor, address);
    if (connect_rc < 0) { flat_tcp_socket_close(descriptor); return -1; }
    if (connect_rc == 0 && flat_tcp_socket_get_local_address(descriptor, &local) != 0) {
        flat_tcp_socket_close(descriptor);
        return -1;
    }
    if (flat_io_service_add(tcp->service, (intptr_t)descriptor,
            (connect_rc == 1 || peer->tls_transport) ? FLAT_IO_EVENT_WRITE : FLAT_IO_EVENT_READ,
            TCP_PEER_TOKEN | peer->id) != 0) {
        flat_tcp_socket_close(descriptor);
        return -1;
    }
    if (!tcp->service_started) {
        if (flat_io_service_start(tcp->service) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)descriptor);
            flat_tcp_socket_close(descriptor);
            return -1;
        }
        tcp->service_started = 1;
    }
    peer->descriptor = descriptor;
    peer->connecting = connect_rc == 1;
    peer->resolving = 0;
    peer->registered = 1;
    if (peer->tls_transport) {
        peer->remote_address = *address;
        if (connect_rc == 0 && flat_tcp_socket_get_local_address(descriptor,
                &peer->local_address) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)descriptor);
            peer->registered = 0;
            peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
            (void)flat_tcp_socket_close(descriptor);
            return -1;
        }
        *publish_open = 0;
    } else {
        *publish_open = !peer->connecting;
    }
    return 0;
}

/* Called with tcp->mutex held. Try each DNS candidate until a socket is
 * accepted by the poller. A nonblocking connect in progress counts as an
 * accepted attempt; the I/O callback will advance to the next candidate if
 * its asynchronous completion fails. The original deadline is never reset. */
static int tcp_resolver_try_next_locked(FlatRuntimeTcp *tcp, TcpPeer *peer,
                                        int *publish_open) {
    if (!tcp || !peer || !publish_open) return -1;
    *publish_open = 0;
    while (peer->next_address_index < peer->resolved_address_count) {
        uint64_t now = tcp_now_ms();
        const FlatTcpAddress *address;
        if (peer->connect_deadline_ms && now && now >= peer->connect_deadline_ms)
            return -1;
        address =
            &peer->resolved_addresses[peer->next_address_index++];
        if (tcp_resolver_attach_locked(tcp, peer, address, publish_open) == 0)
            return 0;
    }
    return -1;
}

static void *tcp_resolver_worker(void *opaque) {
    FlatRuntimeTcp *tcp = (FlatRuntimeTcp *)opaque;
    for (;;) {
        TcpResolveJob *job;
        struct addrinfo hints, *results = NULL, *ai;
        FlatTcpAddress *addresses = NULL;
        size_t address_count = 0;
        char service[8];
        int gai_rc, attached = 0, publish_open = 0, deadline_expired = 0;
        int deadline_tls_transport = 0;
        uint64_t source_id = 0;
        TcpPeer *peer;
        if (flat_mutex_lock(&tcp->mutex) != 0) return NULL;
        while (!tcp->resolver_stopping && (!tcp->resolver_head
#ifdef FLAT_RUNTIME_TESTING
               || tcp->resolver_test_paused
#endif
               ))
            if (flat_cond_wait(&tcp->resolver_cond, &tcp->mutex) != 0) {
                tcp->resolver_stopping = 1;
                break;
            }
        if (tcp->resolver_stopping) {
            flat_mutex_unlock(&tcp->mutex);
            return NULL;
        }
        job = tcp->resolver_head;
        tcp->resolver_head = job->next;
        if (!tcp->resolver_head) tcp->resolver_tail = NULL;
        if (tcp->resolver_queued) tcp->resolver_queued--;
        peer = tcp_find_peer(tcp, job->peer_id);
        if (!peer || peer->closed || !peer->resolving || tcp->destroying) {
            flat_mutex_unlock(&tcp->mutex);
            free(job->host); free(job);
            continue;
        }
        source_id = peer->source_id;
#ifdef FLAT_RUNTIME_TESTING
        tcp->resolver_test_active_count++;
        (void)flat_cond_broadcast(&tcp->resolver_cond);
        while (!tcp->resolver_stopping && tcp->resolver_test_active_paused) {
            if (flat_cond_wait(&tcp->resolver_cond, &tcp->mutex) != 0) {
                tcp->resolver_stopping = 1;
                break;
            }
        }
        if (tcp->resolver_stopping) {
            if (tcp->resolver_test_active_count) tcp->resolver_test_active_count--;
            (void)flat_cond_broadcast(&tcp->resolver_cond);
            flat_mutex_unlock(&tcp->mutex);
            free(job->host);
            free(job);
            return NULL;
        }
#endif
        flat_mutex_unlock(&tcp->mutex);

        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        (void)snprintf(service, sizeof service, "%u", (unsigned)job->port);
        gai_rc = getaddrinfo(job->host, service, &hints, &results);
        if (gai_rc == 0) {
            addresses = (FlatTcpAddress *)calloc(TCP_RESOLVER_ADDRESS_MAX, sizeof *addresses);
            if (addresses) {
                for (ai = results; ai && address_count < TCP_RESOLVER_ADDRESS_MAX; ai = ai->ai_next) {
                    FlatTcpAddress address;
                    size_t i;
                    int duplicate = 0;
                    if (tcp_resolve_address(ai, job->port, &address) != 0) continue;
                    for (i = 0; i < address_count; ++i) {
                        if (addresses[i].family == address.family &&
                            addresses[i].port == address.port &&
                            memcmp(addresses[i].address, address.address,
                                   address.family == 4 ? 4u : 16u) == 0) {
                            duplicate = 1;
                            break;
                        }
                    }
                    if (!duplicate) addresses[address_count++] = address;
                }
            }
        }
        if (results) freeaddrinfo(results);
#ifdef FLAT_RUNTIME_TESTING
        /* Pause after DNS has completed but before the resolved candidates are
         * attached to the peer. The worker deliberately waits without holding
         * tcp->mutex so tcpClose() can win this race deterministically. */
        if (flat_mutex_lock(&tcp->mutex) == 0) {
            tcp->resolver_test_attach_count++;
            (void)flat_cond_broadcast(&tcp->resolver_cond);
            while (!tcp->resolver_stopping && tcp->resolver_test_attach_paused)
                if (flat_cond_wait(&tcp->resolver_cond, &tcp->mutex) != 0) {
                    tcp->resolver_stopping = 1;
                    break;
                }
            if (tcp->resolver_test_attach_count) tcp->resolver_test_attach_count--;
            (void)flat_cond_broadcast(&tcp->resolver_cond);
            flat_mutex_unlock(&tcp->mutex);
        }
#endif
        if (addresses && address_count && flat_mutex_lock(&tcp->mutex) == 0) {
            peer = tcp_find_peer(tcp, job->peer_id);
            if (!tcp->destroying && peer && !peer->closed && peer->resolving) {
                peer->resolved_addresses = addresses;
                peer->resolved_address_count = address_count;
                addresses = NULL;
                if (tcp_resolver_try_next_locked(tcp, peer, &publish_open) == 0) {
                    attached = 1;
                    source_id = peer->source_id;
                    /* Publish while holding the registry lock so tcpClose() or
                     * runtime teardown cannot overtake a late DNS completion. */
                    if (publish_open) (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN);
                }
            }
            flat_mutex_unlock(&tcp->mutex);
        }
        free(addresses);
        if (!attached) {
            int removed = 0;
            if (flat_mutex_lock(&tcp->mutex) == 0) {
                peer = tcp_find_peer(tcp, job->peer_id);
                if (peer && peer->resolving && !tcp->destroying) {
                    source_id = peer->source_id;
                    deadline_expired = peer->connect_deadline_ms &&
                        tcp_now_ms() >= peer->connect_deadline_ms;
                    deadline_tls_transport = peer->tls_transport;
                    tcp_peer_unlink_locked(tcp, peer);
                    peer->closed = 1;
                    removed = 1;
                }
                flat_mutex_unlock(&tcp->mutex);
            }
            if (removed) {
                if (deadline_expired && deadline_tls_transport)
                    (void)tcp_publish_error(tcp, source_id, "tls-connect", "timeout",
                                            "TLS TCP connection deadline expired");
                else if (deadline_expired)
                    (void)tcp_publish_error(tcp, source_id, "connect", "timeout",
                                            "TCP connection deadline expired");
                else
                    (void)tcp_publish_error(tcp, source_id,
                            gai_rc == 0 ? "connect" : "resolve",
                            gai_rc == 0 ? "io" : "dns",
                            gai_rc == 0 ? "all resolved TCP addresses failed to connect" :
                                          "TCP hostname resolution failed");
                (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
                tcp_peer_free(peer);
            }
        }
#ifdef FLAT_RUNTIME_TESTING
        if (flat_mutex_lock(&tcp->mutex) == 0) {
            if (tcp->resolver_test_active_count) tcp->resolver_test_active_count--;
            (void)flat_cond_broadcast(&tcp->resolver_cond);
            flat_mutex_unlock(&tcp->mutex);
        }
#endif
        free(job->host); free(job);
    }
}

static int tcp_resolver_start_locked(FlatRuntimeTcp *tcp) {
    unsigned i;
    if (tcp->resolver_started) return 0;
    if (!flat_threads_supported()) return -1;
    tcp->resolver_stopping = 0;
    for (i = 0; i < TCP_RESOLVER_WORKERS; ++i) {
        if (flat_thread_create(&tcp->resolver_threads[i], tcp_resolver_worker, tcp) != 0) {
            tcp->resolver_stopping = 1;
            (void)flat_cond_broadcast(&tcp->resolver_cond);
            flat_mutex_unlock(&tcp->mutex);
            while (tcp->resolver_thread_count) {
                unsigned index = --tcp->resolver_thread_count;
                if (flat_thread_join(&tcp->resolver_threads[index]) != 0) {
                    (void)flat_mutex_lock(&tcp->mutex);
                    return -1;
                }
            }
            if (flat_mutex_lock(&tcp->mutex) != 0) return -1;
            tcp->resolver_stopping = 0;
            return -1;
        }
        tcp->resolver_thread_count++;
    }
    tcp->resolver_started = 1;
    return 0;
}

static int tcp_resolver_enqueue(FlatRuntimeTcp *tcp, const char *host, uint16_t port,
                                uint32_t timeout_ms, void *attachment,
                                void (*release_attachment)(void *),
                                uint64_t *out_socket_id, uint64_t *out_source_id) {
    TcpResolveJob *job = NULL;
    TcpPeer *peer = NULL;
    uint64_t source_id = 0, socket_id = 0;
    size_t host_len = strlen(host);
    int rc = -1;
    if (!host_len || host_len > TCP_HOST_MAX) return -1;
    job = (TcpResolveJob *)calloc(1, sizeof *job);
    peer = (TcpPeer *)calloc(1, sizeof *peer);
    if (!job || !peer || !(job->host = (char *)malloc(host_len + 1)) ||
        !(peer->output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX)) ||
        flat_runtime_allocate_socket_source_id(tcp->runtime, &source_id) != 0) goto done;
    memcpy(job->host, host, host_len + 1);
    peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    peer->source_id = source_id;
    peer->resolving = 1;
    peer->attachment = attachment;
    peer->release_attachment = release_attachment;
    if (attachment) {
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
        peer->tls_transport = 1;
        peer->tls_handshake_pending = 1;
        peer->tls_plain_output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX);
        if (!peer->tls_plain_output) goto done;
#else
        goto done;
#endif
    }
    job->port = port;
    flat_mutex_lock(&tcp->mutex);
    if (tcp->destroying || tcp->resolver_queued >= TCP_RESOLVER_QUEUE_MAX ||
        tcp_resolver_start_locked(tcp) != 0 || tcp_timer_start_locked(tcp) != 0 ||
        !(socket_id = tcp_next_id(tcp))) {
        flat_mutex_unlock(&tcp->mutex); goto done;
    }
    peer->id = socket_id;
    peer->connect_deadline_ms = tcp_now_ms() + timeout_ms;
    job->peer_id = socket_id;
    peer->next = tcp->peers; tcp->peers = peer; tcp->peer_count++;
    if (tcp->resolver_tail) tcp->resolver_tail->next = job;
    else tcp->resolver_head = job;
    tcp->resolver_tail = job;
    tcp->resolver_queued++;
    (void)flat_cond_signal(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    *out_socket_id = socket_id;
    *out_source_id = source_id;
    return 0;
done:
    if (peer) {
        /* Failed enqueue leaves ownership of the caller's attachment intact. */
        peer->attachment = NULL;
        peer->release_attachment = NULL;
        tcp_peer_free(peer);
    }
    if (job) { free(job->host); free(job); }
    return rc;
}

FlatRuntimeTcp *flat_runtime_tcp_create(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp;
    if (!runtime) return NULL;
    tcp = (FlatRuntimeTcp *)calloc(1, sizeof *tcp);
    if (!tcp) return NULL;
    if (flat_mutex_init(&tcp->mutex) != 0) { free(tcp); return NULL; }
    if (flat_cond_init(&tcp->resolver_cond) != 0) { flat_mutex_destroy(&tcp->mutex); free(tcp); return NULL; }
    if (flat_tcp_platform_init() != 0) { flat_cond_destroy(&tcp->resolver_cond); flat_mutex_destroy(&tcp->mutex); free(tcp); return NULL; }
    tcp->service = flat_io_service_create(tcp_io_callback, tcp);
    if (!tcp->service) {
        (void)flat_tcp_platform_cleanup(); flat_cond_destroy(&tcp->resolver_cond); flat_mutex_destroy(&tcp->mutex); free(tcp); return NULL;
    }
    tcp->runtime = runtime; tcp->next_id = 1;
    return tcp;
}

int flat_runtime_tcp_destroy(FlatRuntimeTcp *tcp) {
    TcpListener *l; TcpPeer *p;
    if (!tcp) return 0;
    flat_mutex_lock(&tcp->mutex);
    tcp->destroying = 1;
    tcp->resolver_stopping = 1;
    tcp->timer_stopping = 1;
    (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    if (tcp->timer_started) {
        if (flat_thread_join(&tcp->timer_thread) != 0) return -1;
        tcp->timer_started = 0;
    }
    while (tcp->resolver_thread_count) {
        if (flat_thread_join(&tcp->resolver_threads[--tcp->resolver_thread_count]) != 0) return -1;
    }
    tcp->resolver_started = 0;
    while (tcp->resolver_head) {
        TcpResolveJob *job = tcp->resolver_head;
        tcp->resolver_head = job->next;
        free(job->host); free(job);
    }
    tcp->resolver_tail = NULL; tcp->resolver_queued = 0;
    if (tcp->service) {
        if (flat_io_service_destroy(tcp->service) != 0) return -1;
        tcp->service = NULL;
    }
    while ((l = tcp->listeners) != NULL) {
        tcp->listeners = l->next;
        if (l->descriptor != FLAT_TCP_INVALID_DESCRIPTOR) (void)flat_tcp_socket_close(l->descriptor);
        if (l->policy && l->release_policy) l->release_policy(l->policy);
        free(l);
    }
    while ((p = tcp->peers) != NULL) {
        tcp->peers = p->next; tcp_peer_free(p);
    }
    (void)flat_tcp_platform_cleanup();
    flat_cond_destroy(&tcp->resolver_cond);
    flat_mutex_destroy(&tcp->mutex); free(tcp); return 0;
}

int flat_runtime_tcp_connect(FlatRuntime *runtime, const char *host, uint16_t port,
                             uint32_t timeout_ms,
                             uint64_t *out_socket_id, uint64_t *out_source_id) {
    return flat_runtime_tcp_connect_with_attachment(runtime, host, port, timeout_ms,
            NULL, NULL, out_socket_id, out_source_id);
}

int flat_runtime_tcp_connect_with_attachment(FlatRuntime *runtime, const char *host,
                             uint16_t port, uint32_t timeout_ms,
                             void *attachment, void (*release_attachment)(void *),
                             uint64_t *out_socket_id, uint64_t *out_source_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    FlatTcpAddress address, local;
    FlatTcpDescriptor descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    TcpPeer *peer = NULL;
    uint64_t source_id = 0, socket_id = 0;
    int connect_rc, connecting;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (!tcp || !host || !*host || !out_socket_id || !out_source_id ||
        timeout_ms < 1u || timeout_ms > TCP_CONNECT_TIMEOUT_MAX_MS) return -1;
    if (flat_tcp_address_parse(host, port, &address) != 0)
        return tcp_resolver_enqueue(tcp, host, port, timeout_ms, attachment,
                release_attachment, out_socket_id, out_source_id);
    if (flat_tcp_socket_create_for_address(&address, &descriptor) != 0) return -1;
    connect_rc = flat_tcp_socket_connect(descriptor, &address);
    if (connect_rc < 0) { flat_tcp_socket_close(descriptor); return -1; }
    peer = (TcpPeer *)calloc(1, sizeof *peer);
    if (!peer || !(peer->output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX)) ||
        (attachment && !(peer->tls_plain_output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX))) ||
        flat_runtime_allocate_socket_source_id(runtime, &source_id) != 0) {
        if (peer) tcp_peer_free(peer);
        flat_tcp_socket_close(descriptor);
        return -1;
    }
    peer->descriptor = descriptor;
    peer->source_id = source_id;
    peer->attachment = attachment;
    peer->release_attachment = release_attachment;
    peer->tls_transport = attachment != NULL;
    peer->tls_handshake_pending = attachment != NULL;
    peer->remote_address = address;
    peer->connecting = connect_rc == 1;
    if (peer->connecting || peer->tls_handshake_pending)
        peer->connect_deadline_ms = tcp_now_ms() + timeout_ms;
    connecting = peer->connecting;
    if (!peer->connecting && flat_tcp_socket_get_local_address(descriptor, &local) != 0) {
        peer->attachment = NULL; peer->release_attachment = NULL;
        tcp_peer_free(peer); flat_tcp_socket_close(descriptor); return -1;
    }
    if (!peer->connecting) peer->local_address = local;
    flat_mutex_lock(&tcp->mutex);
    if ((peer->connecting || peer->tls_handshake_pending) &&
        tcp_timer_start_locked(tcp) != 0) {
        flat_mutex_unlock(&tcp->mutex); peer->attachment = NULL;
        peer->release_attachment = NULL; tcp_peer_free(peer);
        flat_tcp_socket_close(descriptor); return -1;
    }
    socket_id = tcp_next_id(tcp);
    if (!socket_id || tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex); peer->attachment = NULL;
        peer->release_attachment = NULL; tcp_peer_free(peer);
        flat_tcp_socket_close(descriptor); return -1;
    }
    peer->id = socket_id;
    peer->next = tcp->peers; tcp->peers = peer; tcp->peer_count++;
    if (flat_io_service_add(tcp->service, (intptr_t)descriptor,
            connecting ? FLAT_IO_EVENT_WRITE : (peer->tls_transport ? FLAT_IO_EVENT_WRITE : FLAT_IO_EVENT_READ),
            TCP_PEER_TOKEN | socket_id) != 0) {
        tcp_peer_unlink_locked(tcp, peer);
        flat_mutex_unlock(&tcp->mutex); peer->attachment = NULL;
        peer->release_attachment = NULL; tcp_peer_free(peer);
        flat_tcp_socket_close(descriptor); return -1;
    }
    peer->registered = 1;
    if (!tcp->service_started) {
        if (flat_io_service_start(tcp->service) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)descriptor);
            tcp_peer_unlink_locked(tcp, peer);
            flat_mutex_unlock(&tcp->mutex); peer->attachment = NULL;
            peer->release_attachment = NULL; tcp_peer_free(peer);
            flat_tcp_socket_close(descriptor); return -1;
        }
        tcp->service_started = 1;
    }
    flat_mutex_unlock(&tcp->mutex);
    if (!connecting && !peer->tls_transport)
        (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN);
    *out_socket_id = socket_id;
    *out_source_id = source_id;
    return 0;
}

#ifdef FLAT_RUNTIME_TESTING
int flat_runtime_tcp_test_resolver_pause(FlatRuntime *runtime, int paused) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    if (!tcp || (paused != 0 && paused != 1) || flat_mutex_lock(&tcp->mutex) != 0)
        return -1;
    if (tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex);
        return -1;
    }
    tcp->resolver_test_paused = paused;
    if (!paused) (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    return 0;
}

int flat_runtime_tcp_test_resolver_active_pause(FlatRuntime *runtime, int paused) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    if (!tcp || (paused != 0 && paused != 1) || flat_mutex_lock(&tcp->mutex) != 0)
        return -1;
    if (tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex);
        return -1;
    }
    tcp->resolver_test_active_paused = paused;
    (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    return 0;
}

int flat_runtime_tcp_test_resolver_active_count(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    int count;
    if (!tcp || flat_mutex_lock(&tcp->mutex) != 0) return -1;
    count = (int)tcp->resolver_test_active_count;
    flat_mutex_unlock(&tcp->mutex);
    return count;
}

int flat_runtime_tcp_test_resolver_attach_pause(FlatRuntime *runtime, int paused) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    if (!tcp || (paused != 0 && paused != 1) || flat_mutex_lock(&tcp->mutex) != 0)
        return -1;
    if (tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex);
        return -1;
    }
    tcp->resolver_test_attach_paused = paused;
    (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    return 0;
}

int flat_runtime_tcp_test_resolver_attach_count(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    int count;
    if (!tcp || flat_mutex_lock(&tcp->mutex) != 0) return -1;
    count = (int)tcp->resolver_test_attach_count;
    flat_mutex_unlock(&tcp->mutex);
    return count;
}

int flat_runtime_tcp_test_connect_event_pause(FlatRuntime *runtime, int paused) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    if (!tcp || (paused != 0 && paused != 1) || flat_mutex_lock(&tcp->mutex) != 0)
        return -1;
    if (tcp->destroying) {
        flat_mutex_unlock(&tcp->mutex);
        return -1;
    }
    tcp->connect_test_event_paused = paused;
    (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    return 0;
}

int flat_runtime_tcp_test_connect_event_count(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    int count;
    if (!tcp || flat_mutex_lock(&tcp->mutex) != 0) return -1;
    count = (int)tcp->connect_test_event_count;
    flat_mutex_unlock(&tcp->mutex);
    return count;
}


int flat_runtime_tcp_test_candidate_transition_pause(FlatRuntime *runtime, int paused) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    if (!tcp || (paused != 0 && paused != 1) || flat_mutex_lock(&tcp->mutex) != 0)
        return -1;
    if (tcp->destroying) { flat_mutex_unlock(&tcp->mutex); return -1; }
    tcp->connect_test_transition_paused = paused;
    (void)flat_cond_broadcast(&tcp->resolver_cond);
    flat_mutex_unlock(&tcp->mutex);
    return 0;
}

int flat_runtime_tcp_test_candidate_transition_count(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    int count;
    if (!tcp || flat_mutex_lock(&tcp->mutex) != 0) return -1;
    count = (int)tcp->connect_test_transition_count;
    flat_mutex_unlock(&tcp->mutex);
    return count;
}

int flat_runtime_tcp_test_pending_timeout(FlatRuntime *runtime, uint32_t timeout_ms,
                                          uint64_t *out_socket_id, uint64_t *out_source_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    uint64_t source_id = 0, socket_id = 0;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (!tcp || !out_socket_id || !out_source_id || timeout_ms < 1u ||
        timeout_ms > TCP_CONNECT_TIMEOUT_MAX_MS) return -1;
    peer = (TcpPeer *)calloc(1, sizeof *peer);
    if (!peer || !(peer->output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX)) ||
        flat_runtime_allocate_socket_source_id(runtime, &source_id) != 0) {
        if (peer) tcp_peer_free(peer);
        return -1;
    }
    peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    peer->source_id = source_id;
    peer->resolving = 1;
    flat_mutex_lock(&tcp->mutex);
    if (tcp->destroying || tcp_timer_start_locked(tcp) != 0 ||
        !(socket_id = tcp_next_id(tcp))) {
        flat_mutex_unlock(&tcp->mutex);
        tcp_peer_free(peer);
        return -1;
    }
    peer->id = socket_id;
    peer->connect_deadline_ms = tcp_now_ms() + timeout_ms;
    peer->next = tcp->peers;
    tcp->peers = peer;
    tcp->peer_count++;
    flat_mutex_unlock(&tcp->mutex);
    *out_socket_id = socket_id;
    *out_source_id = source_id;
    return 0;
}
int flat_runtime_tcp_test_connect_fallback_addresses(FlatRuntime *runtime,
                                           const char *first_host, uint16_t first_port,
                                           const char *second_host, uint16_t second_port,
                                           uint32_t timeout_ms, void *attachment,
                                           void (*release_attachment)(void *),
                                           uint64_t *out_socket_id, uint64_t *out_source_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    uint64_t source_id = 0, socket_id = 0;
    int publish_open = 0;
    FlatTcpAddress first_address, second_address;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (!tcp || !first_host || !second_host || !out_socket_id || !out_source_id ||
        !first_port || !second_port || timeout_ms < 1u ||
        timeout_ms > TCP_CONNECT_TIMEOUT_MAX_MS ||
        flat_tcp_address_parse(first_host, first_port, &first_address) != 0 ||
        flat_tcp_address_parse(second_host, second_port, &second_address) != 0) return -1;
    peer = (TcpPeer *)calloc(1, sizeof *peer);
    if (!peer || !(peer->output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX)) ||
        (attachment && !(peer->tls_plain_output = flat_tcp_buffer_create(TCP_PEER_QUEUE_MAX))) ||
        !(peer->resolved_addresses = (FlatTcpAddress *)calloc(2, sizeof *peer->resolved_addresses)) ||
        flat_runtime_allocate_socket_source_id(runtime, &source_id) != 0) {
        if (peer) tcp_peer_free(peer);
        return -1;
    }
    peer->descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    peer->source_id = source_id;
    peer->attachment = attachment;
    peer->release_attachment = release_attachment;
    peer->tls_transport = attachment != NULL;
    peer->tls_handshake_pending = attachment != NULL;
    peer->resolved_address_count = 2;
    peer->resolved_addresses[0] = first_address;
    peer->resolved_addresses[1] = second_address;
    peer->connect_deadline_ms = tcp_now_ms() + timeout_ms;
    flat_mutex_lock(&tcp->mutex);
    if (tcp->destroying || tcp_timer_start_locked(tcp) != 0 || !(socket_id = tcp_next_id(tcp))) {
        flat_mutex_unlock(&tcp->mutex);
        peer->attachment = NULL;
        peer->release_attachment = NULL;
        tcp_peer_free(peer);
        return -1;
    }
    peer->id = socket_id;
    peer->next = tcp->peers;
    tcp->peers = peer;
    tcp->peer_count++;
    if (tcp_resolver_try_next_locked(tcp, peer, &publish_open) != 0) {
        tcp_peer_unlink_locked(tcp, peer);
        flat_mutex_unlock(&tcp->mutex);
        peer->attachment = NULL;
        peer->release_attachment = NULL;
        tcp_peer_free(peer);
        return -1;
    }
    if (publish_open) (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_OPEN);
    flat_mutex_unlock(&tcp->mutex);
    *out_socket_id = socket_id;
    *out_source_id = source_id;
    return 0;
}

int flat_runtime_tcp_test_connect_fallback_attachment(FlatRuntime *runtime,
                                           uint16_t first_port, uint16_t second_port,
                                           uint32_t timeout_ms, void *attachment,
                                           void (*release_attachment)(void *),
                                           uint64_t *out_socket_id, uint64_t *out_source_id) {
    return flat_runtime_tcp_test_connect_fallback_addresses(runtime, "127.0.0.1", first_port,
            "127.0.0.1", second_port, timeout_ms, attachment, release_attachment,
            out_socket_id, out_source_id);
}

int flat_runtime_tcp_test_connect_fallback(FlatRuntime *runtime, uint16_t first_port,
                                           uint16_t second_port, uint32_t timeout_ms,
                                           uint64_t *out_socket_id, uint64_t *out_source_id) {
    return flat_runtime_tcp_test_connect_fallback_attachment(runtime, first_port,
            second_port, timeout_ms, NULL, NULL, out_socket_id, out_source_id);
}
#endif

static int tcp_listen_internal(FlatRuntime *runtime, const char *host, uint16_t port,
                            int backlog, void *policy, void *(*clone_policy)(const void *),
                            void (*release_policy)(void *),
                            uint64_t *out_listener_id, uint64_t *out_source_id,
                            uint16_t *out_bound_port) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    FlatTcpAddress address, bound;
    FlatTcpDescriptor descriptor = FLAT_TCP_INVALID_DESCRIPTOR;
    TcpListener *listener;
    uint64_t source_id;
    if (out_listener_id) *out_listener_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (out_bound_port) *out_bound_port = 0;
    if (!tcp || !out_listener_id || !out_source_id || !out_bound_port || backlog < 1 ||
        (policy && (!release_policy || !clone_policy)) ||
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
    /* Install the policy before registering the descriptor: the I/O callback
     * can never observe a TLS listener without its immutable policy. */
    listener->policy = policy; listener->clone_policy = clone_policy;
    listener->release_policy = release_policy;
    if (flat_io_service_add(tcp->service, (intptr_t)descriptor, FLAT_IO_EVENT_READ, listener->id) != 0) {
        listener->policy = NULL; listener->clone_policy = NULL; listener->release_policy = NULL;
        flat_mutex_unlock(&tcp->mutex); free(listener); flat_tcp_socket_close(descriptor); return -1;
    }
    listener->next = tcp->listeners; tcp->listeners = listener;
    if (!tcp->service_started) {
        if (flat_io_service_start(tcp->service) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)descriptor);
            tcp->listeners = listener->next;
            listener->policy = NULL; listener->clone_policy = NULL; listener->release_policy = NULL;
            flat_mutex_unlock(&tcp->mutex); free(listener); flat_tcp_socket_close(descriptor); return -1;
        }
        tcp->service_started = 1;
    }
    *out_listener_id = listener->id; *out_source_id = source_id; *out_bound_port = bound.port;
    flat_mutex_unlock(&tcp->mutex); return 0;
}

int flat_runtime_tcp_listen(FlatRuntime *runtime, const char *host, uint16_t port,
                            int backlog, uint64_t *out_listener_id,
                            uint64_t *out_source_id, uint16_t *out_bound_port) {
    return tcp_listen_internal(runtime, host, port, backlog, NULL, NULL, NULL,
                               out_listener_id, out_source_id, out_bound_port);
}

int flat_runtime_tcp_listen_with_policy(FlatRuntime *runtime, const char *host,
                            uint16_t port, int backlog, void *policy,
                            void *(*clone_policy)(const void *),
                            void (*release_policy)(void *),
                            uint64_t *out_listener_id, uint64_t *out_source_id,
                            uint16_t *out_bound_port) {
    if (!policy || !clone_policy || !release_policy) return -1;
    return tcp_listen_internal(runtime, host, port, backlog, policy, clone_policy, release_policy,
                               out_listener_id, out_source_id, out_bound_port);
}

int flat_runtime_tcp_peer_source(FlatRuntime *runtime, uint64_t socket_id,
                                 uint64_t *out_source_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    int found = 0;
    if (out_source_id) *out_source_id = 0;
    if (!tcp || !socket_id || !out_source_id) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed) {
        *out_source_id = peer->source_id;
        found = 1;
    }
    flat_mutex_unlock(&tcp->mutex);
    return found ? 0 : -1;
}

int flat_runtime_tcp_peer_policy_clone(FlatRuntime *runtime, uint64_t socket_id,
                                       void **out_policy,
                                       void (**out_release_policy)(void *)) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    int rc = -1;
    if (out_policy) *out_policy = NULL;
    if (out_release_policy) *out_release_policy = NULL;
    if (!tcp || !socket_id || !out_policy || !out_release_policy) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed) {
        if (!peer->policy) rc = 1;
        else if (peer->clone_policy && (*out_policy = peer->clone_policy(peer->policy)) != NULL) {
            *out_release_policy = peer->release_policy; rc = 0;
        }
    }
    flat_mutex_unlock(&tcp->mutex);
    return rc;
}

int flat_runtime_tcp_peer_attachment_set(FlatRuntime *runtime, uint64_t socket_id,
                                         void *attachment,
                                         void (*release_attachment)(void *)) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    int rc = -1;
    if (!tcp || !socket_id || !attachment || !release_attachment) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed) {
        if (peer->attachment) rc = 1;
        else {
            peer->attachment = attachment;
            peer->release_attachment = release_attachment;
            rc = 0;
        }
    }
    flat_mutex_unlock(&tcp->mutex);
    return rc;
}

int flat_runtime_tcp_peer_attachment_access(FlatRuntime *runtime, uint64_t socket_id,
                                         FlatRuntimeTcpPeerAttachmentFn callback,
                                         void *context) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    int rc = -1;
    if (!tcp || !socket_id || !callback) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed) {
        if (!peer->attachment) rc = 1;
        else rc = callback(peer->attachment, context);
    }
    flat_mutex_unlock(&tcp->mutex);
    return rc;
}

int flat_runtime_tcp_peer_publish_ready(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    TcpListener *listener;
    int rc = -1;
    if (!tcp || !socket_id) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed && peer->policy) {
        if (peer->events_published) rc = 1;
        else if ((listener = tcp_find_listener(tcp, peer->listener_id)) != NULL) {
            if (tcp_publish_connection(tcp, listener->source_id, peer->listener_id,
                    peer->id, peer->source_id, &peer->remote_address,
                    &peer->local_address) == 0 &&
                tcp_publish_simple(tcp, peer->source_id, FLAT_SOCKET_EVENT_OPEN) == 0) {
                peer->events_published = 1;
                rc = 0;
            }
        }
    }
    flat_mutex_unlock(&tcp->mutex);
    return rc;
}

int flat_runtime_tcp_peer_output_pending(FlatRuntime *runtime, uint64_t socket_id,
                                         size_t *out_pending_bytes) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    TcpPeer *peer;
    int found = 0;
    if (out_pending_bytes) *out_pending_bytes = 0;
    if (!tcp || !socket_id || !out_pending_bytes) return -1;
    flat_mutex_lock(&tcp->mutex);
    peer = tcp_find_peer(tcp, socket_id);
    if (peer && !peer->closed) {
        *out_pending_bytes = peer->queued_bytes;
        found = 1;
    }
    flat_mutex_unlock(&tcp->mutex);
    return found ? 0 : -1;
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
    if (l->policy && l->release_policy) l->release_policy(l->policy);
    l->policy = NULL; l->clone_policy = NULL; l->release_policy = NULL;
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
    if (p && p->tls_transport) {
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
        int enc_rc;
        if (p->closed || p->write_closing || p->tls_handshake_pending ||
            !p->events_published || p->tls_plain_queued_bytes + length > TCP_PEER_QUEUE_MAX ||
            p->queued_bytes + p->tls_plain_queued_bytes + length > TCP_PEER_QUEUE_MAX ||
            tcp->queued_bytes + length > TCP_RUNTIME_QUEUE_MAX) {
            int rc = p && !p->closed && !p->write_closing ? 1 : -1;
            flat_mutex_unlock(&tcp->mutex); return rc;
        }
        if (flat_tcp_buffer_append(p->tls_plain_output, data, length) != 0) {
            flat_mutex_unlock(&tcp->mutex); return 1;
        }
        p->tls_plain_queued_bytes += length;
        tcp->queued_bytes += length;
        enc_rc = tcp_tls_encrypt_pending_locked(tcp, p);
        if (enc_rc < 0) {
            uint64_t source = p->source_id;
            (void)flat_io_service_remove(tcp->service, (intptr_t)p->descriptor);
            tcp_peer_unlink_locked(tcp, p); p->closed = 1;
            flat_mutex_unlock(&tcp->mutex); tcp_peer_free(p);
            (void)tcp_publish_error(tcp, source, "tls-write", "tls", "TLS application encryption failed");
            (void)tcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE);
            return -1;
        }
        {
            unsigned wanted = (!p->read_paused && !p->read_eof ? FLAT_IO_EVENT_READ : 0u) |
                              (p->queued_bytes ? FLAT_IO_EVENT_WRITE : 0u);
            if (!wanted) wanted = FLAT_IO_EVENT_READ;
            if (p->registered) {
                if (flat_io_service_modify(tcp->service, (intptr_t)p->descriptor,
                        wanted, TCP_PEER_TOKEN | socket_id) != 0) {
                    flat_mutex_unlock(&tcp->mutex); return -1;
                }
            } else if (flat_io_service_add(tcp->service, (intptr_t)p->descriptor,
                        wanted, TCP_PEER_TOKEN | socket_id) != 0) {
                flat_mutex_unlock(&tcp->mutex); return -1;
            } else p->registered = 1;
        }
        /* The complete plaintext fragment has already been accepted into the
         * peer-owned bounded queue. Internal TLS/ciphertext backpressure must
         * not be reported as caller backpressure, or callers may retry bytes
         * that the runtime already owns and duplicate application data. */
        flat_mutex_unlock(&tcp->mutex); return 0;
#else
        flat_mutex_unlock(&tcp->mutex); return -1;
#endif
    }
    if (!p || p->closed || p->resolving || p->write_closing || p->queued_bytes + length > TCP_PEER_QUEUE_MAX ||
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
    if (!p || p->closed || p->resolving || p->write_closing ||
        (p->tls_transport && (p->tls_handshake_pending || !p->events_published))) {
        flat_mutex_unlock(&tcp->mutex); return -1;
    }
    p->write_closing = 1;
    if (p->tls_transport) {
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
        unsigned wanted = (!p->read_eof && !p->read_paused && !p->tls_cipher_paused
                               ? FLAT_IO_EVENT_READ : 0u) | FLAT_IO_EVENT_WRITE;
        if (p->registered) {
            if (flat_io_service_modify(tcp->service, (intptr_t)p->descriptor,
                    wanted, TCP_PEER_TOKEN | p->id) != 0) {
                p->write_closing = 0;
                flat_mutex_unlock(&tcp->mutex); return -1;
            }
        } else {
            if (flat_io_service_add(tcp->service, (intptr_t)p->descriptor,
                    wanted, TCP_PEER_TOKEN | p->id) != 0) {
                p->write_closing = 0;
                flat_mutex_unlock(&tcp->mutex); return -1;
            }
            p->registered = 1;
        }
#else
        p->write_closing = 0;
        flat_mutex_unlock(&tcp->mutex); return -1;
#endif
    } else if (!p->queued_bytes && flat_tcp_socket_shutdown_write(p->descriptor) != 0) {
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
    (void)flat_runtime_tcp_notify_io(runtime, socket_id, FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP | FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE);
    tcp_peer_free(p); (void)tcp_publish_simple(tcp, source, FLAT_SOCKET_EVENT_CLOSE); return 0;
}

int flat_runtime_tcp_close_all(FlatRuntime *runtime) {
    FlatRuntimeTcp *tcp = flat_runtime_tcp_get(runtime);
    uint64_t id;
    int failed = 0;
    if (!tcp) return 0;
    /* Close peers outside the registry lock: close publishes a terminal socket
     * event and may enter the runtime event broker. */
    for (;;) {
        TcpPeer *peer;
        flat_mutex_lock(&tcp->mutex);
        peer = tcp->peers;
        id = peer ? peer->id : 0;
        flat_mutex_unlock(&tcp->mutex);
        if (!id) break;
        if (flat_runtime_tcp_close(runtime, id) != 0) { failed = 1; break; }
    }
    /* Stop listeners after peers. A listener stop is idempotence-checked and
     * leaves its inactive registry record for normal runtime destruction. */
    for (;;) {
        TcpListener *listener;
        flat_mutex_lock(&tcp->mutex);
        for (listener = tcp->listeners; listener && !listener->active; listener = listener->next) {}
        id = listener ? listener->id : 0;
        flat_mutex_unlock(&tcp->mutex);
        if (!id) break;
        if (flat_runtime_tcp_stop(runtime, id) != 0) { failed = 1; break; }
    }
    return failed ? -1 : 0;
}

void flat_runtime_tcp_event_consumed(FlatRuntimeTcp *tcp, uint64_t source_id) {
    TcpPeer *peer;
    int publish_rc;
    unsigned wanted;
    if (!tcp || !source_id) return;
    flat_mutex_lock(&tcp->mutex);
    for (peer = tcp->peers; peer; peer = peer->next)
        if (peer->source_id == source_id) break;
    if (!peer || peer->closed ||
        ((!peer->read_paused || !peer->pending_receive) && !peer->tls_cipher_paused)) {
        flat_mutex_unlock(&tcp->mutex);
        return;
    }
    publish_rc = 0;
    if (peer->read_paused && peer->pending_receive)
        publish_rc = tcp_publish_receive(tcp, source_id, peer->pending_receive,
                                         peer->pending_receive_length, 0);
    if (publish_rc == -2) {
        flat_mutex_unlock(&tcp->mutex);
        return; /* another WAIT subscriber still has no capacity */
    }
    if (publish_rc < 0) {
        (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
        tcp_peer_unlink_locked(tcp, peer);
        peer->closed = 1;
        flat_mutex_unlock(&tcp->mutex);
        tcp_peer_free(peer);
        (void)tcp_publish_error(tcp, source_id, "receive", publish_rc == -3 ? "overflow" : "io",
                                "TCP receive event could not be resumed; peer closed");
        (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
        return;
    }
    if (peer->pending_receive) {
        free(peer->pending_receive);
        peer->pending_receive = NULL;
        peer->pending_receive_length = 0;
        peer->read_paused = 0;
    }
#if defined(FLAT_WITH_TLS) && FLAT_WITH_TLS
    if (peer->tls_transport) {
        publish_rc = tcp_tls_resume_plain_locked(tcp, peer);
        if (publish_rc < 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
            tcp_peer_unlink_locked(tcp, peer);
            peer->closed = 1;
            flat_mutex_unlock(&tcp->mutex);
            tcp_peer_free(peer);
            (void)tcp_publish_error(tcp, source_id, "receive", "tls",
                                    "unable to resume buffered TLS plaintext");
            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
            return;
        }
        if (publish_rc == 1) {
            flat_mutex_unlock(&tcp->mutex);
            return; /* another plaintext fragment is waiting for the broker */
        }
    }
#endif
    wanted = (!peer->read_eof && !peer->tls_cipher_paused ? FLAT_IO_EVENT_READ : 0u) |
             ((peer->queued_bytes ||
               (peer->tls_transport && peer->write_closing &&
                !peer->tls_shutdown_started)) ? FLAT_IO_EVENT_WRITE : 0u);
    if (!wanted) {
        if (peer->registered && flat_io_service_remove(tcp->service,
                (intptr_t)peer->descriptor) != 0) {
            tcp_peer_unlink_locked(tcp, peer);
            peer->closed = 1;
            flat_mutex_unlock(&tcp->mutex);
            tcp_peer_free(peer);
            (void)tcp_publish_error(tcp, source_id, "receive", "io",
                                    "unable to pause TLS peer readiness");
            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
            return;
        }
        peer->registered = 0;
        flat_mutex_unlock(&tcp->mutex);
        return;
    }
    if (peer->registered) {
        if (flat_io_service_modify(tcp->service, (intptr_t)peer->descriptor,
                                   wanted, TCP_PEER_TOKEN | peer->id) != 0) {
            (void)flat_io_service_remove(tcp->service, (intptr_t)peer->descriptor);
            tcp_peer_unlink_locked(tcp, peer);
            peer->closed = 1;
            flat_mutex_unlock(&tcp->mutex);
            tcp_peer_free(peer);
            (void)tcp_publish_error(tcp, source_id, "receive", "io",
                                    "unable to resume TCP read readiness");
            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
            return;
        }
    } else {
        if (flat_io_service_add(tcp->service, (intptr_t)peer->descriptor,
                                wanted, TCP_PEER_TOKEN | peer->id) != 0) {
            tcp_peer_unlink_locked(tcp, peer);
            peer->closed = 1;
            flat_mutex_unlock(&tcp->mutex);
            tcp_peer_free(peer);
            (void)tcp_publish_error(tcp, source_id, "receive", "io",
                                    "unable to re-register paused TCP peer");
            (void)tcp_publish_simple(tcp, source_id, FLAT_SOCKET_EVENT_CLOSE);
            return;
        }
        peer->registered = 1;
    }
    flat_mutex_unlock(&tcp->mutex);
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
    if (p) state = (p->connecting || p->resolving) ? 3 : (p->read_eof ? 2 : 1);
    flat_mutex_unlock(&tcp->mutex); return state;
}
