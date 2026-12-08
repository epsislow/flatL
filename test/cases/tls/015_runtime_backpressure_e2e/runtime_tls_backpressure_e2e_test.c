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

#define PAYLOAD_SIZE (6u * 1024u * 1024u)
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

typedef struct WriterArgs { SSL *ssl; const unsigned char *data; size_t length; int result; } WriterArgs;
#ifdef _WIN32
static DWORD WINAPI writer_main(LPVOID opaque) {
#else
static void *writer_main(void *opaque) {
#endif
    WriterArgs *a = (WriterArgs *)opaque;
    size_t offset = 0;
    a->result = 0;
    while (offset < a->length) {
        int chunk = (int)((a->length - offset) > 16384u ? 16384u : (a->length - offset));
        int n = SSL_write(a->ssl, a->data + offset, chunk);
        if (n <= 0) {
            int e = SSL_get_error(a->ssl, n);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) continue;
            a->result = -1; break;
        }
        offset += (size_t)n;
    }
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
    uint64_t listener = 0, listener_source = 0, connection_sub = 0;
    uint64_t peer = 0, peer_source = 0, receive_sub = 0;
    uint16_t port = 0;
    unsigned char *payload = NULL;
    size_t received = 0;
    uint64_t expected_hash = UINT64_C(14695981039346656037), actual_hash = UINT64_C(14695981039346656037);
    int rc = 1, connect_rc, i;
    WriterArgs writer;
#ifdef _WIN32
    HANDLE writer_thread = NULL;
#else
    pthread_t writer_thread;
    int writer_started = 0;
#endif
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value); memset(&writer, 0, sizeof writer);
    CHECK(argc == 3);
    payload = (unsigned char *)malloc(PAYLOAD_SIZE);
    CHECK(payload != NULL);
    for (i = 0; i < (int)PAYLOAD_SIZE; ++i) payload[i] = (unsigned char)((i * 31 + 7) & 0xff);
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
    peer = (uint64_t)flat_number_as_f64(&value);
    CHECK(flat_obj_get(coll, event.u.coll_id, "sourceId", &value) == 0 && value.tag == VAL_NUMBER);
    peer_source = (uint64_t)flat_number_as_f64(&value);
    CHECK(peer && peer_source);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_subscribe(rt, peer_source, "socket", "receive", &receive_sub) == 0);

    writer.ssl = client_ssl; writer.data = payload; writer.length = PAYLOAD_SIZE;
#ifdef _WIN32
    writer_thread = CreateThread(NULL, 0, writer_main, &writer, 0, NULL); CHECK(writer_thread != NULL);
#else
    CHECK(pthread_create(&writer_thread, NULL, writer_main, &writer) == 0); writer_started = 1;
#endif
    /* The default receive subscription is bounded at 256 events. Reaching the
     * limit proves the real runtime broker has applied WAIT backpressure. */
    for (i = 0; i < 4000 && flat_runtime_event_pending(rt, receive_sub) < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i)
        pause_ms(2);
    CHECK(flat_runtime_event_pending(rt, receive_sub) == FLAT_RUNTIME_EVENT_QUEUE_MAX);

    /* Consume until all bytes sent by the independent TLS writer are delivered.
     * Each dequeue notifies FlatRuntimeTcp and must resume retained plaintext. */
    for (i = 0; i < 20000 && received < PAYLOAD_SIZE; ++i) {
        int pending = flat_runtime_event_pending(rt, receive_sub);
        if (pending <= 0) { pause_ms(2); continue; }
        while (pending-- > 0) {
            size_t length = 0;
            const uint8_t *bytes;
            CHECK(flat_runtime_event_next(rt, receive_sub, coll, pool, NULL, &event) == 1);
            CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
            bytes = flat_pool_read(pool, value.u.ref_id, &length);
            CHECK(bytes != NULL && length > 0 && received + length <= PAYLOAD_SIZE);
            actual_hash = hash_bytes(actual_hash, bytes, length);
            received += length;
            flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
        }
    }
    CHECK(received == PAYLOAD_SIZE);
    CHECK(actual_hash == expected_hash);
#ifdef _WIN32
    CHECK(WaitForSingleObject(writer_thread, 10000) == WAIT_OBJECT_0);
    CloseHandle(writer_thread); writer_thread = NULL;
#else
    CHECK(pthread_join(writer_thread, NULL) == 0); writer_started = 0;
#endif
    CHECK(writer.result == 0);
    CHECK(flat_runtime_event_pending(rt, receive_sub) == 0);
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    /* Closing the socket first also releases a writer blocked by a failed
     * backpressure assertion, so cleanup cannot hang waiting for that thread. */
    if (client_fd != FLAT_TCP_INVALID_DESCRIPTOR) {
        flat_tcp_socket_close(client_fd);
        client_fd = FLAT_TCP_INVALID_DESCRIPTOR;
    }
#ifdef _WIN32
    if (writer_thread) { (void)WaitForSingleObject(writer_thread, 10000); CloseHandle(writer_thread); }
#else
    if (writer_started) (void)pthread_join(writer_thread, NULL);
#endif
    if (client_ssl) { SSL_free(client_ssl); }
    if (client_context) SSL_CTX_free(client_context);
    if (rt) {
        if (receive_sub) (void)flat_runtime_event_unsubscribe(rt, receive_sub);
        if (connection_sub) (void)flat_runtime_event_unsubscribe(rt, connection_sub);
        if (peer) (void)flat_runtime_tcp_close(rt, peer);
        if (listener) (void)flat_runtime_tcp_stop(rt, listener);
        (void)flat_runtime_destroy(rt);
    }
    if (server_context) flat_tls_context_destroy(server_context);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    free(payload);
    if (rc == 0) { puts("runtime-tls-backpressure-resume-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS backpressure E2E failed (received=%lu/%u)\n",
            (unsigned long)received, (unsigned)PAYLOAD_SIZE);
    return 1;
}
