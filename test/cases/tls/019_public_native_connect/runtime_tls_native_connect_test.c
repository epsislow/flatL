#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_tls.h"
#include "flat_task.h"
#include "flat_number.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_PORT 35443
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; (void)nanosleep(&ts, NULL);
#endif
}
static int wait_event(FlatRuntime *rt, uint64_t sub) {
    int i;
    for (i = 0; i < 2000; ++i) {
        if (flat_runtime_event_pending(rt, sub) > 0) return 0;
        pause_ms(5);
    }
    return -1;
}
static int get_u64(FlatCollectionPool *coll, const FlatValue *obj,
                   const char *key, uint64_t *out) {
    FlatValue v;
    if (!obj || obj->tag != VAL_OBJECT ||
        flat_obj_get(coll, obj->u.coll_id, key, &v) != 0 || v.tag != VAL_NUMBER)
        return -1;
    *out = (uint64_t)flat_number_as_f64(&v);
    return 0;
}
static int check_data(FlatCollectionPool *coll, FlatStringPool *pool,
                      FlatValue *event, const char *expected) {
    FlatValue v; size_t length = 0; const uint8_t *bytes;
    if (flat_obj_get(coll, event->u.coll_id, "data", &v) != 0 || v.tag != VAL_STR_REF)
        return -1;
    bytes = flat_pool_read(pool, v.u.ref_id, &length);
    return bytes && length == strlen(expected) && memcmp(bytes, expected, length) == 0 ? 0 : -1;
}
int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *server = NULL, *client = NULL;
    FlatTlsContext *server_ctx = NULL;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue event;
    FlatTaskId root = 0;
    uint64_t quanta = 0, listener = 0, listener_source = 0, conn_sub = 0;
    uint64_t server_socket = 0, server_source = 0, recv_sub = 0;
    uint16_t bound_port = 0;
    int rc = 1;
    const char payload[] = "flatl-public-tls-connect-ping";
    memset(&bc, 0, sizeof bc); memset(&event, 0, sizeof event);
    CHECK(argc == 4);
    CHECK(flat_fb_load_file(argv[1], &bc) == 0);
    server = flat_runtime_create(NULL); client = flat_runtime_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    server_ctx = flat_tls_server_context_create(argv[2], argv[3], 0, NULL);
    CHECK(server && client && coll && pool && server_ctx);
    CHECK(flat_runtime_tls_listen(server, "127.0.0.1", TEST_PORT, 8, server_ctx,
            &listener, &listener_source, &bound_port) == 0 && bound_port == TEST_PORT);
    CHECK(flat_runtime_event_subscribe(server, listener_source, "socket", "connection", &conn_sub) == 0);
    CHECK(flat_runtime_task_create(client, &bc, NULL, &root) == 0);
    CHECK(flat_runtime_task_start(client, root) == 0);
    CHECK(flat_runtime_schedule(client, 1, 0, &quanta) == 0);
    CHECK(wait_event(server, conn_sub) == 0);
    CHECK(flat_runtime_event_next(server, conn_sub, coll, pool, NULL, &event) == 1);
    CHECK(get_u64(coll, &event, "socketId", &server_socket) == 0 && server_socket != 0);
    CHECK(get_u64(coll, &event, "sourceId", &server_source) == 0 && server_source != 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_event_subscribe(server, server_source, "socket", "receive", &recv_sub) == 0);
    {
        int tries;
        for (tries = 0; tries < 2000; ++tries) {
            (void)flat_runtime_schedule(client, 1, 0, &quanta);
            if (flat_runtime_event_pending(server, recv_sub) > 0) break;
            pause_ms(5);
        }
        CHECK(tries < 2000);
    }
    CHECK(flat_runtime_task_state(client, root) == FLAT_TASK_COMPLETED);
    CHECK(flat_runtime_event_next(server, recv_sub, coll, pool, NULL, &event) == 1);
    CHECK(check_data(coll, pool, &event, payload) == 0);
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (server) {
        if (recv_sub) (void)flat_runtime_event_unsubscribe(server, recv_sub);
        if (conn_sub) (void)flat_runtime_event_unsubscribe(server, conn_sub);
        if (server_socket) (void)flat_runtime_tcp_close(server, server_socket);
        if (listener) (void)flat_runtime_tcp_stop(server, listener);
    }
    if (client && root) (void)flat_runtime_task_destroy(client, root);
    if (client) (void)flat_runtime_destroy(client);
    if (server) (void)flat_runtime_destroy(server);
    if (server_ctx) flat_tls_context_destroy(server_ctx);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    flat_fb_free(&bc);
    if (rc == 0) { puts("runtime-tls-native-connect-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS native connect test failed\n");
    return 1;
}
