#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_tls.h"
#include "flat_tcp_transport.h"
#include "flat_number.h"
#include "flat_value.h"
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAYLOAD_SIZE (8u * 1024u * 1024u)
#define SEND_CHUNK 16384u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

typedef struct ReaderArgs { SSL *ssl; size_t length; uint64_t hash; int result; } ReaderArgs;
#ifdef _WIN32
static DWORD WINAPI reader_main(LPVOID opaque) {
#else
static void *reader_main(void *opaque) {
#endif
    ReaderArgs *a = (ReaderArgs *)opaque;
    unsigned char buf[16384];
    size_t total = 0;
    a->hash = UINT64_C(14695981039346656037); a->result = 0;
    while (total < a->length) {
        int want = (int)((a->length - total) > sizeof buf ? sizeof buf : (a->length - total));
        int n = SSL_read(a->ssl, buf, want);
        if (n <= 0) {
            int e = SSL_get_error(a->ssl, n);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) continue;
            a->result = -1; break;
        }
        {
            int i;
            for (i = 0; i < n; ++i) { a->hash ^= buf[i]; a->hash *= UINT64_C(1099511628211); }
        }
        total += (size_t)n;
    }
    if (total != a->length) a->result = -1;
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; (void)nanosleep(&ts, NULL);
#endif
}

static uint64_t hash_bytes(uint64_t hash, const unsigned char *p, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) { hash ^= p[i]; hash *= UINT64_C(1099511628211); }
    return hash;
}

int main(int argc, char **argv) {
    FlatRuntime *rt = NULL;
    FlatTlsContext *server_context = NULL;
    SSL_CTX *client_context = NULL;
    SSL *client_ssl = NULL;
    FlatTcpAddress address;
    FlatTcpDescriptor client_fd = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue event, value;
    uint64_t listener = 0, listener_source = 0, connection_sub = 0, peer = 0;
    uint16_t port = 0;
    unsigned char *payload = NULL;
    size_t offset = 0;
    uint64_t expected_hash = UINT64_C(14695981039346656037);
    int rc = 1, connect_rc, i, saw_backpressure = 0;
    ReaderArgs reader;
#ifdef _WIN32
    HANDLE reader_thread = NULL;
#else
    pthread_t reader_thread;
    int reader_started = 0;
#endif
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value); memset(&reader, 0, sizeof reader);
    CHECK(argc == 3);
    payload = (unsigned char *)malloc(PAYLOAD_SIZE); CHECK(payload != NULL);
    for (i = 0; i < (int)PAYLOAD_SIZE; ++i) payload[i] = (unsigned char)((i * 17 + 29) & 0xff);
    expected_hash = hash_bytes(expected_hash, payload, PAYLOAD_SIZE);
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    server_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    client_context = SSL_CTX_new(TLS_client_method());
    CHECK(rt && coll && pool && server_context && client_context);
    SSL_CTX_set_verify(client_context, SSL_VERIFY_NONE, NULL);
    CHECK(flat_runtime_tls_listen(rt, "127.0.0.1", 0, 8, server_context,
            &listener, &listener_source, &port) == 0 && listener && port);
    CHECK(flat_runtime_event_subscribe(rt, listener_source, "socket", "connection", &connection_sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", port, &address) == 0);
    CHECK(flat_tcp_socket_create_for_address(&address, &client_fd) == 0);
    connect_rc = flat_tcp_socket_connect(client_fd, &address);
    CHECK(connect_rc == 0 || connect_rc == 1);
    client_ssl = SSL_new(client_context); CHECK(client_ssl != NULL);
    CHECK(SSL_set_fd(client_ssl, (int)client_fd) == 1);
    (void)SSL_set_tlsext_host_name(client_ssl, "localhost");
    {
        int ok = 0;
        for (i = 0; i < 1000; ++i) {
            int h = SSL_connect(client_ssl);
            if (h == 1) { ok = 1; break; }
            if (SSL_get_error(client_ssl, h) != SSL_ERROR_WANT_READ &&
                SSL_get_error(client_ssl, h) != SSL_ERROR_WANT_WRITE) break;
            pause_ms(2);
        }
        CHECK(ok);
    }
    for (i = 0; i < 1000 && flat_runtime_event_pending(rt, connection_sub) < 1; ++i) pause_ms(5);
    CHECK(flat_runtime_event_next(rt, connection_sub, coll, pool, NULL, &event) == 1);
    CHECK(event.tag == VAL_OBJECT && flat_obj_get(coll, event.u.coll_id, "socketId", &value) == 0 && value.tag == VAL_NUMBER);
    peer = (uint64_t)flat_number_as_f64(&value); CHECK(peer != 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    /* Keep the TLS client from reading while filling the runtime's bounded
     * outbound queues. A return of 1 must mean this exact chunk was NOT taken. */
    while (offset < PAYLOAD_SIZE) {
        size_t chunk = PAYLOAD_SIZE - offset;
        int send_rc;
        if (chunk > SEND_CHUNK) chunk = SEND_CHUNK;
        send_rc = flat_runtime_tcp_send(rt, peer, payload + offset, chunk);
        if (send_rc == 0) { offset += chunk; continue; }
        CHECK(send_rc == 1);
        saw_backpressure = 1;
        break;
    }
    CHECK(saw_backpressure);

    reader.ssl = client_ssl; reader.length = PAYLOAD_SIZE;
#ifdef _WIN32
    reader_thread = CreateThread(NULL, 0, reader_main, &reader, 0, NULL); CHECK(reader_thread != NULL);
#else
    CHECK(pthread_create(&reader_thread, NULL, reader_main, &reader) == 0); reader_started = 1;
#endif
    /* Retry only the rejected chunk. Every 0 result transfers ownership to the
     * runtime; 1 leaves offset unchanged and is safe to retry. */
    for (i = 0; offset < PAYLOAD_SIZE && i < 60000; ++i) {
        size_t chunk = PAYLOAD_SIZE - offset;
        int send_rc;
        if (chunk > SEND_CHUNK) chunk = SEND_CHUNK;
        send_rc = flat_runtime_tcp_send(rt, peer, payload + offset, chunk);
        if (send_rc == 0) offset += chunk;
        else if (send_rc == 1) pause_ms(1);
        else CHECK(0);
    }
    CHECK(offset == PAYLOAD_SIZE);
#ifdef _WIN32
    CHECK(WaitForSingleObject(reader_thread, 30000) == WAIT_OBJECT_0);
    CloseHandle(reader_thread); reader_thread = NULL;
#else
    CHECK(pthread_join(reader_thread, NULL) == 0); reader_started = 0;
#endif
    CHECK(reader.result == 0);
    CHECK(reader.hash == expected_hash);
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (client_fd != FLAT_TCP_INVALID_DESCRIPTOR) { flat_tcp_socket_close(client_fd); client_fd = FLAT_TCP_INVALID_DESCRIPTOR; }
#ifdef _WIN32
    if (reader_thread) { (void)WaitForSingleObject(reader_thread, 10000); CloseHandle(reader_thread); }
#else
    if (reader_started) (void)pthread_join(reader_thread, NULL);
#endif
    if (client_ssl) SSL_free(client_ssl);
    if (client_context) SSL_CTX_free(client_context);
    if (rt) {
        if (connection_sub) (void)flat_runtime_event_unsubscribe(rt, connection_sub);
        if (peer) (void)flat_runtime_tcp_close(rt, peer);
        if (listener) (void)flat_runtime_tcp_stop(rt, listener);
        (void)flat_runtime_destroy(rt);
    }
    if (server_context) flat_tls_context_destroy(server_context);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    free(payload);
    if (rc == 0) { puts("runtime-tls-outbound-backpressure-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS outbound backpressure E2E failed (accepted=%lu/%u, backpressure=%d)\n",
            (unsigned long)offset, (unsigned)PAYLOAD_SIZE, saw_backpressure);
    return 1;
}
