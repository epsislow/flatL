#include "flat_runtime_tls.h"
#include "flat_io_reactor.h"
#include <stdio.h>
#include <string.h>

static FlatTlsContext *g_context;
static FlatTlsContext *g_client_context;
static void *g_attachment;
static void (*g_release)(void *);
static int g_live = 1;

int flat_runtime_tcp_listen_with_policy(FlatRuntime *runtime, const char *host,
        uint16_t port, int backlog, void *policy,
        void *(*clone_policy)(const void *), void (*release_policy)(void *),
        uint64_t *out_listener_id, uint64_t *out_source_id, uint16_t *out_bound_port) {
    (void)runtime; (void)host; (void)port; (void)backlog; (void)policy;
    (void)clone_policy; (void)release_policy; (void)out_listener_id;
    (void)out_source_id; (void)out_bound_port; return -1;
}
int flat_runtime_tcp_peer_policy_clone(FlatRuntime *runtime, uint64_t socket_id,
        void **out_policy, void (**out_release_policy)(void *)) {
    if (!runtime || socket_id != 42 || !g_live || !out_policy || !out_release_policy) return -1;
    *out_policy = flat_tls_context_clone(g_context);
    if (!*out_policy) return -1;
    *out_release_policy = (void (*)(void *))flat_tls_context_destroy;
    return 0;
}
int flat_runtime_tcp_peer_attachment_set(FlatRuntime *runtime, uint64_t socket_id,
        void *attachment, void (*release_attachment)(void *)) {
    if (!runtime || socket_id != 42 || !g_live || !attachment || !release_attachment) return -1;
    if (g_attachment) return 1;
    g_attachment = attachment; g_release = release_attachment; return 0;
}
int flat_runtime_tcp_peer_attachment_access(FlatRuntime *runtime, uint64_t socket_id,
        FlatRuntimeTcpPeerAttachmentFn callback, void *context) {
    if (!runtime || socket_id != 42 || !g_live || !callback) return -1;
    if (!g_attachment) return 1;
    return callback(g_attachment, context);
}

static void cleanup(void) {
    if (g_attachment && g_release) g_release(g_attachment);
    g_attachment = NULL; g_release = NULL; g_live = 0;
    if (g_client_context) flat_tls_context_destroy(g_client_context);
    if (g_context) flat_tls_context_destroy(g_context);
    g_context = NULL;
}

int main(int argc, char **argv) {
    unsigned char cipher[4096];
    FlatTlsStream *client;
    size_t written = 0;
    FlatTlsResult result;
    if (argc != 3) return 2;
    g_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!g_context) return 2;
    if (flat_runtime_tls_peer_stream_ensure((FlatRuntime *)1, 42, 32768, 32768) != 0) { puts("ensure fail"); return 1; }
    if (flat_runtime_tls_peer_stream_state((FlatRuntime *)1, 42) != FLAT_TLS_STATE_HANDSHAKE) { puts("initial state fail"); return 1; }
    result = flat_runtime_tls_peer_handshake_step((FlatRuntime *)1, 42);
    if (result != FLAT_TLS_WANT_IO) { printf("first step %d\n", result); return 1; }
    if (flat_runtime_tls_peer_handshake_events((FlatRuntime *)1, 42) != FLAT_IO_EVENT_READ) { puts("initial interest fail"); return 1; }
    client = NULL;
    g_client_context = flat_tls_client_context_create(0, NULL);
    if (!g_client_context) return 2;
    client = flat_tls_stream_create(g_client_context, FLAT_TLS_CLIENT, NULL, 32768, 32768);
    if (!client) return 2;
    if (flat_tls_stream_pump(client) != FLAT_TLS_WANT_IO) return 1;
    if (flat_tls_stream_drain(client, cipher, sizeof cipher, &written) != 0 || written == 0) return 1;
    if (flat_runtime_tls_peer_cipher_feed((FlatRuntime *)1, 42, cipher, written) != 0) return 1;
    result = flat_runtime_tls_peer_handshake_step((FlatRuntime *)1, 42);
    if (result != FLAT_TLS_WANT_IO) { printf("server step %d\n", result); return 1; }
    if (flat_runtime_tls_peer_handshake_events((FlatRuntime *)1, 42) != FLAT_IO_EVENT_WRITE) { puts("response write interest fail"); return 1; }
    if (flat_runtime_tls_peer_cipher_drain((FlatRuntime *)1, 42, cipher, sizeof cipher, &written) != 0 || written == 0) return 1;
    if (flat_runtime_tls_peer_handshake_events((FlatRuntime *)1, 42) != FLAT_IO_EVENT_READ) { puts("post-drain read interest fail"); return 1; }
    flat_tls_stream_destroy(client);
    flat_tls_context_destroy(g_client_context); g_client_context = NULL;
    cleanup();
    puts("TLS peer handshake step selects READ/WRITE readiness without write-spin: PASS");
    return 0;
}
