#include "flat_runtime_tls.h"
#include "flat_io_reactor.h"
#include <stdio.h>

static FlatTlsContext *g_context;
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
    if (g_context) flat_tls_context_destroy(g_context);
    g_context = NULL;
}

int main(int argc, char **argv) {
    FlatTlsContext *client_context = NULL;
    FlatTlsStream *client = NULL;
    unsigned char wire[32768];
    size_t wire_length = 0;
    int events = 0, drive_rc, iteration;
    FlatTlsResult client_rc;
    if (argc != 3) return 2;
    g_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    client_context = flat_tls_client_context_create(0, NULL);
    if (!g_context || !client_context) goto fail;
    client = flat_tls_stream_create(client_context, FLAT_TLS_CLIENT, NULL, 32768, 32768);
    if (!client) goto fail;

    drive_rc = flat_runtime_tls_peer_handshake_drive((FlatRuntime *)1, 42,
                    32768, 32768, &events);
    if (drive_rc != 1 || events != FLAT_IO_EVENT_READ) {
        puts("automatic driver did not request initial READ"); goto fail;
    }

    /* Exchange TLS records through the same bounded feed/drain interface used
     * by the future TCP accept path. No application handshake call is needed. */
    for (iteration = 0; iteration < 20; ++iteration) {
        client_rc = flat_tls_stream_pump(client);
        if (client_rc == FLAT_TLS_ERROR) goto fail;
        if (flat_tls_stream_drain(client, wire, sizeof wire, &wire_length) != 0) goto fail;
        {
            size_t server_output = 0;
            drive_rc = flat_runtime_tls_peer_handshake_io((FlatRuntime *)1, 42,
                    wire_length ? wire : NULL, wire_length,
                    wire, sizeof wire, &server_output, &events);
            if (drive_rc < 0) goto fail;
            wire_length = server_output;
        }
        if (wire_length && flat_tls_stream_feed(client, wire, wire_length) != 0) goto fail;
        if (drive_rc == 0 && flat_tls_stream_state(client) == FLAT_TLS_STATE_OPEN) break;
    }
    if (iteration == 20 || drive_rc != 0 || events != 0 ||
        flat_runtime_tls_peer_stream_state((FlatRuntime *)1, 42) != FLAT_TLS_STATE_OPEN ||
        flat_tls_stream_state(client) != FLAT_TLS_STATE_OPEN) {
        puts("automatic server handshake did not reach OPEN"); goto fail;
    }
    flat_tls_stream_destroy(client);
    flat_tls_context_destroy(client_context);
    cleanup();
    puts("TLS automatic server handshake I/O pump reaches OPEN with bounded ciphertext exchange: PASS");
    return 0;
fail:
    if (client) flat_tls_stream_destroy(client);
    if (client_context) flat_tls_context_destroy(client_context);
    cleanup();
    return 1;
}
