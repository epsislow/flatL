#include "flat_runtime_tls.h"

/* Keep the runtime publication adapter separate from the independently
 * compiled TLS policy/stream unit tests. */
typedef struct FlatRuntimeTlsPendingContext {
    size_t pending_ciphertext;
} FlatRuntimeTlsPendingContext;

static int flat_runtime_tls_pending_ciphertext_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsPendingContext *context = (FlatRuntimeTlsPendingContext *)opaque;
    context->pending_ciphertext = flat_tls_stream_pending_ciphertext(stream);
    return 0;
}

int flat_runtime_tls_peer_publish_ready(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTlsPendingContext context;
    FlatTlsState state;
    size_t queued_tcp_bytes = 0;
    if (!runtime || !socket_id) return -1;
    state = flat_runtime_tls_peer_stream_state(runtime, socket_id);
    if (state != FLAT_TLS_STATE_OPEN) return -1;
    context.pending_ciphertext = 0;
    if (flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_pending_ciphertext_cb, &context) != 0 ||
        context.pending_ciphertext != 0) return 1;
    if (flat_runtime_tcp_peer_output_pending(runtime, socket_id,
            &queued_tcp_bytes) != 0) return -1;
    /* Do not expose connection/open while the server's final handshake flight
     * is still queued in the TCP transport. */
    if (queued_tcp_bytes != 0) return 1;
    return flat_runtime_tcp_peer_publish_ready(runtime, socket_id);
}
