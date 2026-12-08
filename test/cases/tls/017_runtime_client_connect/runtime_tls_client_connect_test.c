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
#include "flat_number.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; (void)nanosleep(&ts, NULL);
#endif
}
static int wait_event(FlatRuntime *rt, uint64_t sub) {
    int i; for (i = 0; i < 2000; ++i) { if (flat_runtime_event_pending(rt, sub) > 0) return 0; pause_ms(5); } return -1;
}
static int get_u64(FlatCollectionPool *coll, const FlatValue *obj, const char *key, uint64_t *out) {
    FlatValue v; if (!obj || obj->tag != VAL_OBJECT || flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 || v.tag != VAL_NUMBER) return -1;
    *out = (uint64_t)flat_number_as_f64(&v); return 0;
}
static int check_data(FlatCollectionPool *coll, FlatStringPool *pool, FlatValue *event,
                      const char *expected) {
    FlatValue v; size_t length = 0; const uint8_t *bytes;
    if (flat_obj_get(coll, event->u.coll_id, "data", &v) != 0 || v.tag != VAL_STR_REF) return -1;
    bytes = flat_pool_read(pool, v.u.ref_id, &length);
    return bytes && length == strlen(expected) && memcmp(bytes, expected, length) == 0 ? 0 : -1;
}
int main(int argc, char **argv) {
    FlatRuntime *server = NULL, *client = NULL;
    FlatTlsContext *server_ctx = NULL, *client_ctx = NULL;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue event; uint64_t listener = 0, listener_source = 0, conn_sub = 0;
    uint64_t client_socket = 0, client_source = 0, client_open_sub = 0, client_recv_sub = 0;
    uint64_t server_socket = 0, server_source = 0, server_recv_sub = 0;
    uint16_t port = 0; int rc = 1;
    const char request[] = "tls-client-runtime-ping", response[] = "tls-client-runtime-pong";
    memset(&event, 0, sizeof event);
    CHECK(argc == 3);
    server = flat_runtime_create(NULL); client = flat_runtime_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    server_ctx = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    client_ctx = flat_tls_client_context_create(1, argv[1]);
    CHECK(server && client && coll && pool && server_ctx && client_ctx);
    CHECK(flat_runtime_tls_listen(server, "127.0.0.1", 0, 8, server_ctx,
            &listener, &listener_source, &port) == 0 && port != 0);
    CHECK(flat_runtime_event_subscribe(server, listener_source, "socket", "connection", &conn_sub) == 0);
    /* Use a DNS name to exercise the asynchronous resolver and hostname check. */
    CHECK(flat_runtime_tls_connect(client, "localhost", port, 5000, client_ctx,
            "localhost", &client_socket, &client_source) == 0);
    CHECK(flat_runtime_event_subscribe(client, client_source, "socket", "open", &client_open_sub) == 0);
    CHECK(flat_runtime_event_subscribe(client, client_source, "socket", "receive", &client_recv_sub) == 0);
    CHECK(wait_event(client, client_open_sub) == 0);
    CHECK(flat_runtime_event_next(client, client_open_sub, coll, pool, NULL, &event) == 1);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(wait_event(server, conn_sub) == 0);
    CHECK(flat_runtime_event_next(server, conn_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_u64(coll, &event, "socketId", &server_socket) == 0 && server_socket != 0);
    CHECK(get_u64(coll, &event, "sourceId", &server_source) == 0 && server_source != 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_subscribe(server, server_source, "socket", "receive", &server_recv_sub) == 0);
    CHECK(flat_runtime_tcp_send(client, client_socket, request, sizeof request - 1) == 0);
    CHECK(wait_event(server, server_recv_sub) == 0);
    CHECK(flat_runtime_event_next(server, server_recv_sub, coll, pool, NULL, &event) == 1);
    CHECK(check_data(coll, pool, &event, request) == 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_tcp_send(server, server_socket, response, sizeof response - 1) == 0);
    CHECK(wait_event(client, client_recv_sub) == 0);
    CHECK(flat_runtime_event_next(client, client_recv_sub, coll, pool, NULL, &event) == 1);
    CHECK(check_data(coll, pool, &event, response) == 0);
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (client) {
        if (client_recv_sub) (void)flat_runtime_event_unsubscribe(client, client_recv_sub);
        if (client_open_sub) (void)flat_runtime_event_unsubscribe(client, client_open_sub);
        if (client_socket) (void)flat_runtime_tcp_close(client, client_socket);
        (void)flat_runtime_destroy(client);
    }
    if (server) {
        if (server_recv_sub) (void)flat_runtime_event_unsubscribe(server, server_recv_sub);
        if (conn_sub) (void)flat_runtime_event_unsubscribe(server, conn_sub);
        if (server_socket) (void)flat_runtime_tcp_close(server, server_socket);
        if (listener) (void)flat_runtime_tcp_stop(server, listener);
        (void)flat_runtime_destroy(server);
    }
    if (server_ctx) flat_tls_context_destroy(server_ctx);
    if (client_ctx) flat_tls_context_destroy(client_ctx);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc == 0) { puts("runtime-tls-client-connect-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS client connect test failed\n"); return 1;
}
