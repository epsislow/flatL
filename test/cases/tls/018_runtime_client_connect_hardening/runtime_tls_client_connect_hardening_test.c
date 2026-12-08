#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_tls.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
#endif
}

static int wait_pending(FlatRuntime *rt, uint64_t sub, int wanted) {
    int i;
    for (i = 0; i < 1000; ++i) {
        if (flat_runtime_event_pending(rt, sub) >= wanted) return 0;
        pause_ms(5);
    }
    return -1;
}

static int event_string_is(FlatCollectionPool *coll, FlatStringPool *pool,
                           const FlatValue *event, const char *key,
                           const char *expected) {
    FlatValue value;
    char text[96];
    if (!coll || !pool || !event || event->tag != VAL_OBJECT ||
        flat_obj_get(coll, event->u.coll_id, key, &value) != 0 ||
        flat_value_get_cstr(&value, pool, text, sizeof text) != 0) return 0;
    return strcmp(text, expected) == 0;
}

static int test_cancel_dns(const char *cert, int active) {
    FlatRuntime *rt = NULL;
    FlatTlsContext *ctx = NULL;
    uint64_t socket_id = 0, source_id = 0, error_sub = 0, close_sub = 0, open_sub = 0;
    int rc = -1;
    rt = flat_runtime_create(NULL);
    ctx = flat_tls_client_context_create(1, cert);
    if (!rt || !ctx) goto done;
    if (active) {
        if (flat_runtime_tcp_test_resolver_active_pause(rt, 1) != 0) goto done;
    } else if (flat_runtime_tcp_test_resolver_pause(rt, 1) != 0) goto done;

    if (flat_runtime_tls_connect(rt, "localhost", 443, 300000, ctx, "localhost",
            &socket_id, &source_id) != 0 || !socket_id || !source_id) goto done;
    if (flat_runtime_event_subscribe(rt, source_id, "socket", "error", &error_sub) != 0 ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "close", &close_sub) != 0 ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "open", &open_sub) != 0) goto done;

    if (active) {
        int i;
        for (i = 0; i < 1000 && flat_runtime_tcp_test_resolver_active_count(rt) < 1; ++i)
            pause_ms(5);
        if (flat_runtime_tcp_test_resolver_active_count(rt) != 1) goto done;
    }
    if (flat_runtime_tcp_close(rt, socket_id) != 0 || wait_pending(rt, close_sub, 1) != 0)
        goto done;

    if (active) {
        if (flat_runtime_tcp_test_resolver_active_pause(rt, 0) != 0) goto done;
    } else if (flat_runtime_tcp_test_resolver_pause(rt, 0) != 0) goto done;

    /* The canceled DNS result must not publish an error, open, or second close. */
    pause_ms(250);
    if (flat_runtime_event_pending(rt, error_sub) != 0 ||
        flat_runtime_event_pending(rt, open_sub) != 0 ||
        flat_runtime_event_pending(rt, close_sub) != 1) goto done;
    rc = 0;
done:
    if (rt) (void)flat_runtime_destroy(rt);
    if (ctx) flat_tls_context_destroy(ctx);
    return rc;
}


static int test_cancel_after_dns(void) {
    FlatRuntime *rt = NULL;
    FlatTlsContext *ctx = NULL;
    uint64_t socket_id = 0, source_id = 0, error_sub = 0, close_sub = 0, open_sub = 0;
    int rc = -1, i;
    rt = flat_runtime_create(NULL);
    ctx = flat_tls_client_context_create(0, NULL);
    if (!rt || !ctx) goto done;
    if (flat_runtime_tcp_test_resolver_attach_pause(rt, 1) != 0) goto done;
    if (flat_runtime_tls_connect(rt, "localhost", 443, 300000, ctx, "localhost",
            &socket_id, &source_id) != 0 || !socket_id || !source_id) goto done;
    if (flat_runtime_event_subscribe(rt, source_id, "socket", "error", &error_sub) != 0 ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "close", &close_sub) != 0 ||
        flat_runtime_event_subscribe(rt, source_id, "socket", "open", &open_sub) != 0) goto done;
    for (i = 0; i < 1000 && flat_runtime_tcp_test_resolver_attach_count(rt) < 1; ++i)
        pause_ms(5);
    if (flat_runtime_tcp_test_resolver_attach_count(rt) != 1) goto done;
    if (flat_runtime_tcp_close(rt, socket_id) != 0 || wait_pending(rt, close_sub, 1) != 0)
        goto done;
    if (flat_runtime_tcp_test_resolver_attach_pause(rt, 0) != 0) goto done;
    pause_ms(250);
    if (flat_runtime_event_pending(rt, error_sub) != 0 ||
        flat_runtime_event_pending(rt, open_sub) != 0 ||
        flat_runtime_event_pending(rt, close_sub) != 1) goto done;
    rc = 0;
done:
    if (rt) {
        (void)flat_runtime_tcp_test_resolver_attach_pause(rt, 0);
        if (error_sub) (void)flat_runtime_event_unsubscribe(rt, error_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(rt, close_sub);
        if (open_sub) (void)flat_runtime_event_unsubscribe(rt, open_sub);
        (void)flat_runtime_destroy(rt);
    }
    if (ctx) flat_tls_context_destroy(ctx);
    return rc;
}

static int test_cancel_connect_completion(void) {
    FlatRuntime *server = NULL, *client = NULL;
    FlatTlsContext *client_ctx = NULL;
    uint64_t listener = 0, listener_source = 0, client_socket = 0, client_source = 0;
    uint64_t connection_sub = 0, error_sub = 0, close_sub = 0, open_sub = 0;
    uint16_t port = 0;
    int rc = -1, i;
    server = flat_runtime_create(NULL);
    client = flat_runtime_create(NULL);
    client_ctx = flat_tls_client_context_create(0, NULL);
    if (!server || !client || !client_ctx) goto done;
    if (flat_runtime_tcp_listen(server, "127.0.0.1", 0, 4,
            &listener, &listener_source, &port) != 0 || !port) goto done;
    if (flat_runtime_event_subscribe(server, listener_source, "socket", "connection",
            &connection_sub) != 0) goto done;
    if (flat_runtime_tcp_test_connect_event_pause(client, 1) != 0) goto done;
    if (flat_runtime_tls_connect(client, "127.0.0.1", port, 5000, client_ctx,
            "localhost", &client_socket, &client_source) != 0) goto done;
    if (flat_runtime_event_subscribe(client, client_source, "socket", "error", &error_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "close", &close_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "open", &open_sub) != 0)
        goto done;
    for (i = 0; i < 1000 && flat_runtime_tcp_test_connect_event_count(client) < 1; ++i)
        pause_ms(5);
    if (flat_runtime_tcp_test_connect_event_count(client) != 1) goto done;
    if (flat_runtime_tcp_close(client, client_socket) != 0 ||
        wait_pending(client, close_sub, 1) != 0) goto done;
    if (flat_runtime_tcp_test_connect_event_pause(client, 0) != 0) goto done;
    pause_ms(150);
    if (flat_runtime_event_pending(client, error_sub) != 0 ||
        flat_runtime_event_pending(client, open_sub) != 0 ||
        flat_runtime_event_pending(client, close_sub) != 1) goto done;
    rc = 0;
done:
    if (client) {
        (void)flat_runtime_tcp_test_connect_event_pause(client, 0);
        if (error_sub) (void)flat_runtime_event_unsubscribe(client, error_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(client, close_sub);
        if (open_sub) (void)flat_runtime_event_unsubscribe(client, open_sub);
        if (client_socket) (void)flat_runtime_tcp_close(client, client_socket);
        (void)flat_runtime_destroy(client);
    }
    if (server) {
        if (connection_sub) (void)flat_runtime_event_unsubscribe(server, connection_sub);
        if (listener) (void)flat_runtime_tcp_stop(server, listener);
        (void)flat_runtime_destroy(server);
    }
    if (client_ctx) flat_tls_context_destroy(client_ctx);
    return rc;
}

static int test_handshake_terminal(int cancel_manually) {
    FlatRuntime *server = NULL, *client = NULL;
    FlatTlsContext *client_ctx = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue error_event;
    uint64_t listener = 0, listener_source = 0, client_socket = 0, client_source = 0;
    uint64_t connection_sub = 0, error_sub = 0, close_sub = 0, open_sub = 0;
    uint16_t port = 0;
    int rc = -1;
    memset(&error_event, 0, sizeof error_event);
    server = flat_runtime_create(NULL);
    client = flat_runtime_create(NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    client_ctx = flat_tls_client_context_create(0, NULL);
    if (!server || !client || !coll || !pool || !client_ctx) goto done;
    if (flat_runtime_tcp_listen(server, "127.0.0.1", 0, 4,
            &listener, &listener_source, &port) != 0 || !port) goto done;
    if (flat_runtime_event_subscribe(server, listener_source, "socket", "connection",
            &connection_sub) != 0) goto done;
    if (flat_runtime_tls_connect(client, "127.0.0.1", port,
            cancel_manually ? 5000u : 150u, client_ctx,
            "localhost", &client_socket, &client_source) != 0) goto done;
    if (flat_runtime_event_subscribe(client, client_source, "socket", "error", &error_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "close", &close_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "open", &open_sub) != 0)
        goto done;
    /* A plain TCP listener accepts the connection but never sends a TLS
     * ServerHello, leaving the client deterministically inside its handshake. */
    if (wait_pending(server, connection_sub, 1) != 0) goto done;
    if (flat_runtime_event_pending(client, open_sub) != 0) goto done;
    if (cancel_manually) {
        if (flat_runtime_tcp_close(client, client_socket) != 0) goto done;
        if (wait_pending(client, close_sub, 1) != 0) goto done;
    } else {
        if (wait_pending(client, error_sub, 1) != 0 ||
            wait_pending(client, close_sub, 1) != 0) goto done;
    }
    pause_ms(100);
    if (flat_runtime_event_pending(client, error_sub) != (cancel_manually ? 0 : 1) ||
        flat_runtime_event_pending(client, open_sub) != 0 ||
        flat_runtime_event_pending(client, close_sub) != 1) goto done;
    if (!cancel_manually) {
        if (flat_runtime_event_next(client, error_sub, coll, pool, NULL,
                &error_event) != 1 ||
            !event_string_is(coll, pool, &error_event, "operation", "tls-handshake") ||
            !event_string_is(coll, pool, &error_event, "category", "timeout")) goto done;
    }
    rc = 0;
done:
    flat_value_release(coll, pool, &error_event);
    if (client) {
        if (error_sub) (void)flat_runtime_event_unsubscribe(client, error_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(client, close_sub);
        if (open_sub) (void)flat_runtime_event_unsubscribe(client, open_sub);
        if (client_socket) (void)flat_runtime_tcp_close(client, client_socket);
        (void)flat_runtime_destroy(client);
    }
    if (server) {
        if (connection_sub) (void)flat_runtime_event_unsubscribe(server, connection_sub);
        if (listener) (void)flat_runtime_tcp_stop(server, listener);
        (void)flat_runtime_tcp_close_all(server);
        (void)flat_runtime_destroy(server);
    }
    if (client_ctx) flat_tls_context_destroy(client_ctx);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static int test_verification_failure(const char *cert, const char *key,
                                     const char *peer_hostname, const char *ca_file) {
    FlatRuntime *server = NULL, *client = NULL;
    FlatTlsContext *server_ctx = NULL, *client_ctx = NULL;
    uint64_t listener = 0, listener_source = 0, client_socket = 0, client_source = 0;
    uint64_t error_sub = 0, close_sub = 0, open_sub = 0;
    uint16_t port = 0;
    int rc = -1;
    server = flat_runtime_create(NULL);
    client = flat_runtime_create(NULL);
    server_ctx = flat_tls_server_context_create(cert, key, 0, NULL);
    client_ctx = flat_tls_client_context_create(1, ca_file);
    if (!server || !client || !server_ctx || !client_ctx) goto done;
    if (flat_runtime_tls_listen(server, "127.0.0.1", 0, 4, server_ctx,
            &listener, &listener_source, &port) != 0 || !port) goto done;
    if (flat_runtime_tls_connect(client, "127.0.0.1", port, 5000, client_ctx,
            peer_hostname, &client_socket, &client_source) != 0) goto done;
    if (flat_runtime_event_subscribe(client, client_source, "socket", "error", &error_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "close", &close_sub) != 0 ||
        flat_runtime_event_subscribe(client, client_source, "socket", "open", &open_sub) != 0) goto done;
    if (wait_pending(client, error_sub, 1) != 0 || wait_pending(client, close_sub, 1) != 0)
        goto done;
    if (flat_runtime_event_pending(client, open_sub) != 0 ||
        flat_runtime_event_pending(client, error_sub) != 1 ||
        flat_runtime_event_pending(client, close_sub) != 1) goto done;
    rc = 0;
done:
    if (client) {
        if (error_sub) (void)flat_runtime_event_unsubscribe(client, error_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(client, close_sub);
        if (open_sub) (void)flat_runtime_event_unsubscribe(client, open_sub);
        if (client_socket) (void)flat_runtime_tcp_close(client, client_socket);
        (void)flat_runtime_destroy(client);
    }
    if (server) {
        if (listener) (void)flat_runtime_tcp_stop(server, listener);
        (void)flat_runtime_destroy(server);
    }
    if (server_ctx) flat_tls_context_destroy(server_ctx);
    if (client_ctx) flat_tls_context_destroy(client_ctx);
    return rc;
}


static int test_tls_dns_timeout(void) {
    FlatRuntime *rt = NULL;
    FlatTlsContext *ctx = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue error_event;
    uint64_t socket_id = 0, source_id = 0, error_sub = 0, close_sub = 0, open_sub = 0;
    int rc = -1;
    memset(&error_event, 0, sizeof error_event);
    rt = flat_runtime_create(NULL);
    ctx = flat_tls_client_context_create(0, NULL);
    coll = flat_coll_create();
    pool = flat_pool_create();
    CHECK(rt && ctx && coll && pool);
    CHECK(flat_runtime_tcp_test_resolver_pause(rt, 1) == 0);
    CHECK(flat_runtime_tls_connect(rt, "localhost", 443, 150, ctx, "localhost",
            &socket_id, &source_id) == 0);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "error", &error_sub) == 0);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "close", &close_sub) == 0);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "open", &open_sub) == 0);
    CHECK(wait_pending(rt, error_sub, 1) == 0);
    CHECK(wait_pending(rt, close_sub, 1) == 0);
    CHECK(flat_runtime_tcp_test_resolver_pause(rt, 0) == 0);
    pause_ms(150);
    CHECK(flat_runtime_event_pending(rt, error_sub) == 1);
    CHECK(flat_runtime_event_pending(rt, close_sub) == 1);
    CHECK(flat_runtime_event_pending(rt, open_sub) == 0);
    CHECK(flat_runtime_event_next(rt, error_sub, coll, pool, NULL, &error_event) == 1);
    CHECK(event_string_is(coll, pool, &error_event, "operation", "tls-connect"));
    CHECK(event_string_is(coll, pool, &error_event, "category", "timeout"));
    rc = 0;
done:
    if (rt) {
        (void)flat_runtime_tcp_test_resolver_pause(rt, 0);
        if (error_sub) (void)flat_runtime_event_unsubscribe(rt, error_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(rt, close_sub);
        if (open_sub) (void)flat_runtime_event_unsubscribe(rt, open_sub);
        if (socket_id) (void)flat_runtime_tcp_close(rt, socket_id);
        (void)flat_runtime_destroy(rt);
    }
    flat_value_release(coll, pool, &error_event);
    if (ctx) flat_tls_context_destroy(ctx);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (test_cancel_dns(argv[1], 0) != 0) {
        fprintf(stderr, "TLS client queued-DNS cancellation failed\n"); return 1;
    }
    if (test_cancel_dns(argv[1], 1) != 0) {
        fprintf(stderr, "TLS client active-DNS cancellation failed\n"); return 1;
    }
    if (test_cancel_after_dns() != 0) {
        fprintf(stderr, "TLS client cancellation after DNS completion failed\n"); return 1;
    }
    if (test_cancel_connect_completion() != 0) {
        fprintf(stderr, "TLS client cancellation during TCP connect completion failed\n"); return 1;
    }
    if (test_tls_dns_timeout() != 0) {
        fprintf(stderr, "TLS client DNS deadline classification failed\n"); return 1;
    }
    if (test_handshake_terminal(1) != 0) {
        fprintf(stderr, "TLS client handshake cancellation failed\n"); return 1;
    }
    if (test_handshake_terminal(0) != 0) {
        fprintf(stderr, "TLS client handshake timeout failed\n"); return 1;
    }
    if (test_verification_failure(argv[1], argv[2], "not-localhost.invalid", argv[1]) != 0) {
        fprintf(stderr, "TLS client hostname verification failure was not handled correctly\n"); return 1;
    }
    if (test_verification_failure(argv[1], argv[2], "localhost", NULL) != 0) {
        fprintf(stderr, "TLS client untrusted certificate failure was not handled correctly\n"); return 1;
    }
    puts("runtime-tls-client-connect-hardening-ok");
    return 0;
}
