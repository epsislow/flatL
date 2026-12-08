#include "flat_runtime_tls.h"
static void *flat_runtime_tls_clone_policy(const void *policy) {
    return flat_tls_context_clone((const FlatTlsContext *)policy);
}
static void flat_runtime_tls_release_policy(void *policy) {
    flat_tls_context_destroy((FlatTlsContext *)policy);
}
int flat_runtime_tls_listen(FlatRuntime *runtime, const char *host,
                            uint16_t port, int backlog,
                            const FlatTlsContext *context,
                            uint64_t *out_listener_id,
                            uint64_t *out_source_id,
                            uint16_t *out_bound_port) {
    FlatTlsContext *owned;
    int rc;
    if (!runtime || !host || !context || !out_listener_id || !out_source_id || !out_bound_port) return -1;
    owned = flat_tls_context_clone(context);
    if (!owned) return -1;
    rc = flat_runtime_tcp_listen_with_policy(runtime, host, port, backlog, owned, flat_runtime_tls_clone_policy,
            flat_runtime_tls_release_policy, out_listener_id, out_source_id, out_bound_port);
    if (rc != 0) flat_tls_context_destroy(owned);
    return rc;
}

FlatTlsStream *flat_runtime_tls_peer_stream_create(FlatRuntime *runtime,
                            uint64_t socket_id,
                            size_t plaintext_limit,
                            size_t ciphertext_limit) {
    void *policy = NULL;
    void (*release_policy)(void *) = NULL;
    FlatTlsStream *stream = NULL;
    int rc;
    if (!runtime || !socket_id) return NULL;
    rc = flat_runtime_tcp_peer_policy_clone(runtime, socket_id,
                                             &policy, &release_policy);
    if (rc != 0) return NULL;
    stream = flat_tls_stream_create((FlatTlsContext *)policy, FLAT_TLS_SERVER,
                                    NULL, plaintext_limit, ciphertext_limit);
    if (release_policy) release_policy(policy);
    return stream;
}
