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

#ifdef _WIN32
typedef SOCKET TestSocket;
#else
typedef int TestSocket;
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; (void)nanosleep(&ts, NULL);
#endif
}

static int wait_event(FlatRuntime *rt, uint64_t sub, int wanted) {
    int i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) >= wanted) return 0;
        pause_ms(5);
    }
    return -1;
}

static int get_u64(FlatCollectionPool *coll, const FlatValue *obj,
                   const char *key, uint64_t *out) {
    FlatValue v;
    if (!obj || obj->tag != VAL_OBJECT || flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 ||
        v.tag != VAL_NUMBER) return -1;
    *out = (uint64_t)flat_number_as_f64(&v);
    return 0;
}

static int ssl_write_all(SSL *ssl, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    while (length) {
        int n = SSL_write(ssl, p, length > 0x7fffffffU ? 0x7fffffff : (int)length);
        if (n <= 0) {
            int e = SSL_get_error(ssl, n);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) { pause_ms(2); continue; }
            return -1;
        }
        p += n; length -= (size_t)n;
    }
    return 0;
}

static int ssl_read_exact(SSL *ssl, void *data, size_t length) {
    unsigned char *p = (unsigned char *)data;
    while (length) {
        int n = SSL_read(ssl, p, length > 0x7fffffffU ? 0x7fffffff : (int)length);
        if (n <= 0) {
            int e = SSL_get_error(ssl, n);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) { pause_ms(2); continue; }
            return -1;
        }
        p += n; length -= (size_t)n;
    }
    return 0;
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
    int rc = 1, connect_rc;
    unsigned char response[16];
    const char request[] = "runtime-tls-ping";
    const char expected[] = "runtime-tls-pong";
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value);
    CHECK(argc == 3);
    rt = flat_runtime_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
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
    client_ssl = SSL_new(client_context);
    CHECK(client_ssl != NULL);
    CHECK(SSL_set_fd(client_ssl, (int)client_fd) == 1);
    (void)SSL_set_tlsext_host_name(client_ssl, "localhost");
    {
        int i, ok = 0;
        for (i = 0; i < 1000; ++i) {
            int h = SSL_connect(client_ssl);
            if (h == 1) { ok = 1; break; }
            if (SSL_get_error(client_ssl, h) != SSL_ERROR_WANT_READ &&
                SSL_get_error(client_ssl, h) != SSL_ERROR_WANT_WRITE) break;
            pause_ms(2);
        }
        CHECK(ok);
    }
    CHECK(wait_event(rt, connection_sub, 1) == 0);
    CHECK(flat_runtime_event_next(rt, connection_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_u64(coll, &event, "socketId", &peer) == 0 && peer != 0);
    CHECK(get_u64(coll, &event, "sourceId", &peer_source) == 0 && peer_source != 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_subscribe(rt, peer_source, "socket", "receive", &receive_sub) == 0);
    CHECK(ssl_write_all(client_ssl, request, sizeof request - 1) == 0);
    CHECK(wait_event(rt, receive_sub, 1) == 0);
    CHECK(flat_runtime_event_next(rt, receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
    {
        size_t length = 0;
        const uint8_t *bytes = flat_pool_read(pool, value.u.ref_id, &length);
        CHECK(bytes && length == sizeof request - 1 && memcmp(bytes, request, length) == 0);
    }
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_tcp_send(rt, peer, expected, sizeof expected - 1) == 0);
    CHECK(ssl_read_exact(client_ssl, response, sizeof expected - 1) == 0);
    CHECK(memcmp(response, expected, sizeof expected - 1) == 0);

    /* A real TLS close_notify must become the runtime's receive EOF event. */
    CHECK(SSL_shutdown(client_ssl) >= 0);
    CHECK(wait_event(rt, receive_sub, 1) == 0);
    CHECK(flat_runtime_event_next(rt, receive_sub, coll, pool, NULL, &event) == 1);
    CHECK(flat_obj_get(coll, event.u.coll_id, "eof", &value) == 0 &&
          value.tag == VAL_BOOL && value.u.boolean);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_tcp_shutdown_write(rt, peer) == 0);
    {
        int i, closed = 0;
        for (i = 0; i < 1000; ++i) {
            int n = SSL_read(client_ssl, response, sizeof response);
            if (n <= 0 && SSL_get_error(client_ssl, n) == SSL_ERROR_ZERO_RETURN) { closed = 1; break; }
            if (n <= 0 && SSL_get_error(client_ssl, n) != SSL_ERROR_WANT_READ &&
                SSL_get_error(client_ssl, n) != SSL_ERROR_WANT_WRITE) break;
            pause_ms(2);
        }
        CHECK(closed);
    }
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (client_ssl) { (void)SSL_shutdown(client_ssl); SSL_free(client_ssl); }
    if (client_context) SSL_CTX_free(client_context);
    if (client_fd != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client_fd);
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
    if (rc == 0) { puts("runtime-tls-real-socket-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS real socket end-to-end test failed\n");
    return 1;
}
