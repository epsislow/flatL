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
#include <string.h>

#define TEST_PORT 35444
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)
static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; (void)nanosleep(&ts, NULL);
#endif
}
static int wait_event(FlatRuntime *server, FlatRuntime *client, uint64_t sub, uint64_t *quanta) {
    int i;
    for (i = 0; i < 2000; ++i) {
        (void)flat_runtime_schedule(server, 1, 0, quanta);
        (void)flat_runtime_schedule(client, 1, 0, quanta);
        if (flat_runtime_event_pending(client, sub) > 0) return 0;
        pause_ms(5);
    }
    return -1;
}
static int check_data(FlatCollectionPool *coll, FlatStringPool *pool, FlatValue *event, const char *expected) {
    FlatValue v; size_t length = 0; const uint8_t *bytes;
    if (!event || event->tag != VAL_OBJECT || flat_obj_get(coll, event->u.coll_id, "data", &v) != 0 || v.tag != VAL_STR_REF) return -1;
    bytes = flat_pool_read(pool, v.u.ref_id, &length);
    return bytes && length == strlen(expected) && memcmp(bytes, expected, length) == 0 ? 0 : -1;
}
int main(int argc, char **argv) {
    FlatBytecode bc; FlatRuntime *server = NULL, *client = NULL; FlatTlsContext *client_ctx = NULL;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL; FlatValue event;
    FlatTaskId root = 0; uint64_t quanta = 0, socket_id = 0, source_id = 0, open_sub = 0, recv_sub = 0;
    int rc = 1; const char payload[] = "flatl-public-tls-listen-echo";
    memset(&bc, 0, sizeof bc); memset(&event, 0, sizeof event);
    CHECK(argc == 3); CHECK(flat_fb_load_file(argv[1], &bc) == 0);
    server = flat_runtime_create(NULL); client = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(server && client && coll && pool);
    CHECK(flat_runtime_task_create(server, &bc, NULL, &root) == 0);
    CHECK(flat_runtime_task_start(server, root) == 0);
    CHECK(flat_runtime_schedule(server, 1, 0, &quanta) == 0);
    client_ctx = flat_tls_client_context_create(1, argv[2]); CHECK(client_ctx);
    CHECK(flat_runtime_tls_connect(client, "127.0.0.1", TEST_PORT, 5000, client_ctx,
            "localhost", &socket_id, &source_id) == 0 && socket_id && source_id);
    CHECK(flat_runtime_event_subscribe(client, source_id, "socket", "open", &open_sub) == 0);
    CHECK(flat_runtime_event_subscribe(client, source_id, "socket", "receive", &recv_sub) == 0);
    CHECK(wait_event(server, client, open_sub, &quanta) == 0);
    CHECK(flat_runtime_event_next(client, open_sub, coll, pool, NULL, &event) == 1);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    CHECK(flat_runtime_tcp_send(client, socket_id, payload, sizeof payload - 1) == 0);
    CHECK(wait_event(server, client, recv_sub, &quanta) == 0);
    CHECK(flat_runtime_event_next(client, recv_sub, coll, pool, NULL, &event) == 1);
    CHECK(check_data(coll, pool, &event, payload) == 0);
    rc = 0;
done:
    flat_value_release(coll, pool, &event);
    if (client && socket_id) (void)flat_runtime_tcp_close(client, socket_id);
    if (server && root) (void)flat_runtime_task_destroy(server, root);
    if (server) (void)flat_runtime_destroy(server);
    if (client) (void)flat_runtime_destroy(client);
    if (client_ctx) flat_tls_context_destroy(client_ctx);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    flat_fb_free(&bc);
    if (rc == 0) { puts("runtime-tls-native-listen-e2e-ok"); return 0; }
    fprintf(stderr, "runtime TLS native listen test failed\n"); return 1;
}
