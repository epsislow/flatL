#ifndef FLAT_RUNTIME_TLS_H
#define FLAT_RUNTIME_TLS_H
#include "flat_runtime_tcp.h"
#include "flat_tls.h"
#include "flat_tls_stream.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Listener ownership adapter only. Accepted peers remain raw TCP until the
 * subsequent handshake and encrypted data-path stages are implemented. */
int flat_runtime_tls_listen(FlatRuntime *runtime, const char *host,
                            uint16_t port, int backlog,
                            const FlatTlsContext *context,
                            uint64_t *out_listener_id,
                            uint64_t *out_source_id,
                            uint16_t *out_bound_port);

/* Create a server-side TLS stream from the immutable policy snapshot captured
 * for an accepted peer. The returned stream is owned by the caller and starts
 * in HANDSHAKE state. The peer must belong to a TLS listener. The policy
 * snapshot is released before return; the stream retains the OpenSSL context
 * through its SSL connection. Returns NULL for raw TCP peers or on failure. */
FlatTlsStream *flat_runtime_tls_peer_stream_create(FlatRuntime *runtime,
                            uint64_t socket_id,
                            size_t plaintext_limit,
                            size_t ciphertext_limit);
#ifdef __cplusplus
}
#endif
#endif
