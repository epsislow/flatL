#include "flat_runtime_tls.h"
#include <stdio.h>

static FlatTlsState g_state = FLAT_TLS_STATE_HANDSHAKE;
static size_t g_tls_pending;
static size_t g_tcp_pending;
static int g_publish_calls;

size_t flat_tls_stream_pending_ciphertext(const FlatTlsStream *stream) {
    (void)stream;
    return g_tls_pending;
}

FlatTlsState flat_runtime_tls_peer_stream_state(FlatRuntime *runtime, uint64_t socket_id) {
    (void)runtime; (void)socket_id;
    return g_state;
}

int flat_runtime_tls_peer_stream_access(FlatRuntime *runtime, uint64_t socket_id,
        FlatRuntimeTlsPeerStreamFn callback, void *context) {
    (void)runtime; (void)socket_id;
    return callback((FlatTlsStream *)1, context);
}

int flat_runtime_tcp_peer_output_pending(FlatRuntime *runtime, uint64_t socket_id,
        size_t *out_pending_bytes) {
    (void)runtime; (void)socket_id;
    *out_pending_bytes = g_tcp_pending;
    return 0;
}

int flat_runtime_tcp_peer_publish_ready(FlatRuntime *runtime, uint64_t socket_id) {
    (void)runtime; (void)socket_id;
    ++g_publish_calls;
    return 0;
}

int main(void) {
    FlatRuntime *runtime = (FlatRuntime *)1;
    if (flat_runtime_tls_peer_publish_ready(runtime, 7) != -1 || g_publish_calls) return 1;
    g_state = FLAT_TLS_STATE_OPEN;
    g_tls_pending = 128;
    if (flat_runtime_tls_peer_publish_ready(runtime, 7) != 1 || g_publish_calls) return 1;
    g_tls_pending = 0;
    g_tcp_pending = 64;
    if (flat_runtime_tls_peer_publish_ready(runtime, 7) != 1 || g_publish_calls) return 1;
    g_tcp_pending = 0;
    if (flat_runtime_tls_peer_publish_ready(runtime, 7) != 0 || g_publish_calls != 1) return 1;
    puts("TLS publication waits for OPEN and fully flushed handshake ciphertext: PASS");
    return 0;
}
