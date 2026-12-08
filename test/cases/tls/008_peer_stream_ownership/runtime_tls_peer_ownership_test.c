#include "flat_runtime_tls.h"
#include <stdio.h>
#include <string.h>

static FlatTlsContext *g_context;
static void *g_attachment;
static void (*g_release)(void *);
static int g_live = 1;
static int g_tls_peer = 1;
static int g_releases;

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
        void **out_policy, void (**out_release_policy)(void *)) {
    if (!runtime || socket_id != 42 || !g_live || !out_policy || !out_release_policy) return -1;
    *out_policy = NULL; *out_release_policy = NULL;
    if (!g_tls_peer) return 1;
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

static int inspect_stream(FlatTlsStream *stream, void *context) {
    int *calls = (int *)context;
    if (!stream || flat_tls_stream_state(stream) != FLAT_TLS_STATE_HANDSHAKE) return -1;
    ++*calls;
    return 0;
}

static void peer_teardown(void) {
    if (g_attachment && g_release) {
        void *attachment = g_attachment;
        void (*release)(void *) = g_release;
        g_attachment = NULL; g_release = NULL;
        release(attachment); ++g_releases;
    }
    g_live = 0;
}

int main(int argc, char **argv) {
    int calls = 0;
    if (argc != 3) return 2;
    g_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!g_context) return 2;
    if (flat_runtime_tls_peer_stream_ensure((FlatRuntime *)1, 42, 32768, 32768) != 0) return 1;
    if (!g_attachment || flat_runtime_tls_peer_stream_ensure((FlatRuntime *)1, 42, 32768, 32768) != 0) return 1;
    if (flat_runtime_tls_peer_stream_access((FlatRuntime *)1, 42, inspect_stream, &calls) != 0 || calls != 1) return 1;
    flat_tls_context_destroy(g_context); g_context = NULL;
    if (flat_runtime_tls_peer_stream_access((FlatRuntime *)1, 42, inspect_stream, &calls) != 0 || calls != 2) return 1;
    peer_teardown();
    if (g_releases != 1 || g_attachment || flat_runtime_tls_peer_stream_access((FlatRuntime *)1, 42, inspect_stream, &calls) != -1) return 1;
    puts("TLS peer-owned stream attachment, borrowing, and teardown: PASS");
    return 0;
}
