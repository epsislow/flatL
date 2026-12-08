#include "flat_runtime_tls.h"
#include <stdio.h>
#include <string.h>

static FlatTlsContext *g_context;
static int g_peer_mode;
int flat_runtime_tcp_peer_attachment_set(FlatRuntime *runtime, uint64_t socket_id,
        void *attachment, void (*release_attachment)(void *)) {
    (void)runtime; (void)socket_id; (void)attachment; (void)release_attachment; return -1;
}
int flat_runtime_tcp_peer_attachment_access(FlatRuntime *runtime, uint64_t socket_id,
        FlatRuntimeTcpPeerAttachmentFn callback, void *context) {
    (void)runtime; (void)socket_id; (void)callback; (void)context; return -1;
}
int flat_runtime_tcp_listen_with_policy(FlatRuntime *runtime, const char *host,
        uint16_t port, int backlog, void *policy,
        void *(*clone_policy)(const void *), void (*release_policy)(void *),
        uint64_t *out_listener_id, uint64_t *out_source_id, uint16_t *out_bound_port) {
    (void)runtime; (void)host; (void)port; (void)backlog; (void)policy;
    (void)clone_policy; (void)release_policy; (void)out_listener_id;
    (void)out_source_id; (void)out_bound_port;
    return -1;
}
int flat_runtime_tcp_peer_policy_clone(FlatRuntime *runtime, uint64_t socket_id,
                                       void **out_policy,
                                       void (**out_release_policy)(void *)) {
    if (!runtime || socket_id != 42 || !out_policy || !out_release_policy) return -1;
    *out_policy = NULL; *out_release_policy = NULL;
    if (g_peer_mode == 1) return 1; /* ordinary TCP peer */
    if (g_peer_mode == 2) return -1;
    *out_policy = flat_tls_context_clone(g_context);
    if (!*out_policy) return -1;
    *out_release_policy = (void (*)(void *))flat_tls_context_destroy;
    return 0;
}

int main(int argc, char **argv) {
    FlatTlsStream *stream;
    if (argc != 3) return 2;
    g_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!g_context) return 2;
    stream = flat_runtime_tls_peer_stream_create((FlatRuntime *)1, 42, 32768, 32768);
    if (!stream || flat_tls_stream_state(stream) != FLAT_TLS_STATE_HANDSHAKE) return 1;
    /* The peer-policy clone was released by the adapter. The stream remains
       valid because its SSL connection retains the underlying SSL_CTX. */
    flat_tls_context_destroy(g_context); g_context = NULL;
    if (flat_tls_stream_state(stream) != FLAT_TLS_STATE_HANDSHAKE) return 1;
    flat_tls_stream_destroy(stream);
    g_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!g_context) return 2;
    g_peer_mode = 1;
    if (flat_runtime_tls_peer_stream_create((FlatRuntime *)1, 42, 32768, 32768)) return 1;
    g_peer_mode = 2;
    if (flat_runtime_tls_peer_stream_create((FlatRuntime *)1, 42, 32768, 32768)) return 1;
    flat_tls_context_destroy(g_context); g_context = NULL;
    puts("TLS accepted peer stream creation and policy lifetime: PASS");
    return 0;
}
