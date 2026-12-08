#include "flat_runtime_tls.h"
#include <stdio.h>
static void *captured_policy;
static void (*captured_release)(void *);
static void *(*captured_clone)(const void *);
static int fail_listener;
int flat_runtime_tcp_peer_attachment_set(FlatRuntime *runtime, uint64_t socket_id,
        void *attachment, void (*release_attachment)(void *)) {
    (void)runtime; (void)socket_id; (void)attachment; (void)release_attachment; return -1;
}
int flat_runtime_tcp_peer_attachment_access(FlatRuntime *runtime, uint64_t socket_id,
        FlatRuntimeTcpPeerAttachmentFn callback, void *context) {
    (void)runtime; (void)socket_id; (void)callback; (void)context; return -1;
}
int flat_runtime_tcp_peer_policy_clone(FlatRuntime *runtime, uint64_t socket_id,
        void **out_policy, void (**out_release_policy)(void *)) {
    (void)runtime; (void)socket_id;
    if (out_policy) *out_policy = NULL;
    if (out_release_policy) *out_release_policy = NULL;
    return 1;
}
int flat_runtime_tcp_listen_with_policy(FlatRuntime *runtime, const char *host,
        uint16_t port, int backlog, void *policy, void *(*clone_policy)(const void *),
        void (*release_policy)(void *),
        uint64_t *out_listener_id, uint64_t *out_source_id, uint16_t *out_bound_port) {
    if (!runtime || !host || !policy || !clone_policy || !release_policy || port != 443 || backlog != 16) return -1;
    if (fail_listener) return -1;
    captured_policy = policy; captured_clone = clone_policy; captured_release = release_policy;
    *out_listener_id = 7; *out_source_id = 9; *out_bound_port = 443; return 0;
}
int main(int argc, char **argv) {
    FlatTlsContext *ctx; uint64_t listener = 0, source = 0; uint16_t bound = 0; int rc;
    if (argc != 3) return 2;
    ctx = flat_tls_server_context_create(argv[1], argv[2], 0, NULL); if (!ctx) return 2;
    rc = flat_runtime_tls_listen((FlatRuntime *)1, "127.0.0.1", 443, 16, ctx, &listener, &source, &bound);
    if (rc || !captured_policy || captured_policy == ctx || !captured_clone || !captured_release || listener != 7 || source != 9 || bound != 443) { flat_tls_context_destroy(ctx); return 1; }
    { FlatTlsContext *peer_copy = (FlatTlsContext *)captured_clone(captured_policy);
      if (!peer_copy || peer_copy == captured_policy) return 1;
      flat_tls_context_destroy(peer_copy); }
    flat_tls_context_destroy(ctx); captured_release(captured_policy); captured_policy = NULL;
    ctx = flat_tls_server_context_create(argv[1], argv[2], 0, NULL); if (!ctx) return 2;
    fail_listener = 1;
    rc = flat_runtime_tls_listen((FlatRuntime *)1, "127.0.0.1", 443, 16, ctx, &listener, &source, &bound);
    flat_tls_context_destroy(ctx);
    if (rc == 0) return 1;
    puts("TLS runtime listener policy clone and failure ownership: PASS"); return 0;
}
