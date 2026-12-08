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
#include "flat_runtime_tcp.h"
#include "flat_runtime_tls.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>

#define RAW_PORT 35444
#define TLS_PORT 35445
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto done; } } while (0)

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
#endif
}

static int run_program(const char *path, FlatTaskState expected_state) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    FlatVmResult result;
    uint64_t quanta = 0;
    FlatTaskState state = FLAT_TASK_CREATED;
    int i, rc = -1;
    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (flat_fb_load_file(path, &bc) != 0) goto done;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) goto done;
    for (i = 0; i < 3000; ++i) {
        if (flat_runtime_schedule(runtime, 1, 0, &quanta) != 0) goto done;
        state = flat_runtime_task_state(runtime, root);
        if (state == FLAT_TASK_COMPLETED || state == FLAT_TASK_FAILED ||
            state == FLAT_TASK_CANCELLED) break;
        pause_ms(5);
    }
    if (state != expected_state) {
        (void)flat_runtime_task_result(runtime, root, &result);
        fprintf(stderr, "unexpected FlatL task state for %s: got=%d expected=%d diagnostic=%s\n",
                path, (int)state, (int)expected_state, result.diagnostic);
        goto done;
    }
    /* Event-handler tasks spawned by task.spawnFor() are independent of the
     * root task; continue scheduling briefly so their callbacks can run. */
    if (expected_state == FLAT_TASK_COMPLETED) {
        for (i = 0; i < 80; ++i) {
            if (flat_runtime_schedule(runtime, 1, 0, &quanta) != 0) goto done;
            pause_ms(2);
        }
    }
    rc = 0;
done:
    if (runtime) (void)flat_runtime_destroy(runtime);
    flat_fb_free(&bc);
    return rc;
}

int main(int argc, char **argv) {
    FlatRuntime *server = NULL;
    FlatTlsContext *server_ctx = NULL;
    uint64_t raw_listener = 0, raw_source = 0;
    uint64_t tls_listener = 0, tls_source = 0;
    uint16_t raw_bound = 0, tls_bound = 0;
    int rc = 1;
    if (argc != 6) return 2;

    server = flat_runtime_create(NULL);
    server_ctx = flat_tls_server_context_create(argv[4], argv[5], 0, NULL);
    CHECK(server && server_ctx);
    CHECK(flat_runtime_tcp_listen(server, "127.0.0.1", RAW_PORT, 8,
            &raw_listener, &raw_source, &raw_bound) == 0 && raw_bound == RAW_PORT);
    CHECK(flat_runtime_tls_listen(server, "127.0.0.1", TLS_PORT, 8, server_ctx,
            &tls_listener, &tls_source, &tls_bound) == 0 && tls_bound == TLS_PORT);

    /* Raw TCP accepts but deliberately sends no TLS handshake response. The
     * FlatL client aborts via sockets.tcpClose() while the handshake is pending. */
    CHECK(run_program(argv[1], FLAT_TASK_COMPLETED) == 0);
    puts("public-tls-cancel-program-ok");

    /* A real TLS listener presents a trusted certificate for localhost. The
     * public API requests another peer identity; handlers assert error then
     * close and reject both open and malformed error metadata. */
    CHECK(run_program(argv[2], FLAT_TASK_COMPLETED) == 0);
    puts("public-tls-hostname-program-ok");

    /* Invalid CA path fails client-context creation before peer registration. */
    CHECK(run_program(argv[3], FLAT_TASK_FAILED) == 0);
    puts("public-tls-invalid-ca-sync-failure");
    rc = 0;
done:
    if (server) {
        if (tls_listener) (void)flat_runtime_tcp_stop(server, tls_listener);
        if (raw_listener) (void)flat_runtime_tcp_stop(server, raw_listener);
        (void)flat_runtime_destroy(server);
    }
    if (server_ctx) flat_tls_context_destroy(server_ctx);
    if (rc == 0) { puts("runtime-tls-native-connect-lifecycle-ok"); return 0; }
    fprintf(stderr, "runtime TLS native connect lifecycle test failed\n");
    return 1;
}
