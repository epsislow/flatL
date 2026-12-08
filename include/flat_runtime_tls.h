#ifndef FLAT_RUNTIME_TLS_H
#define FLAT_RUNTIME_TLS_H
#include "flat_runtime_tcp.h"
#include "flat_tls.h"
#include "flat_tls_stream.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Create a TLS server listener. Accepted peers complete their TLS handshake
 * automatically inside the existing FlatRuntimeTcp I/O service. The runtime
 * publishes connection/open only after the handshake flight is fully flushed;
 * application receive events contain plaintext and tcp_send encrypts it. */
/* Create an outbound TLS connection. The TLS handshake is automatic; the
 * socket source publishes open only after certificate/hostname verification.
 * timeout_ms bounds DNS resolution, TCP connection, and the TLS handshake. */
int flat_runtime_tls_connect(FlatRuntime *runtime, const char *host, uint16_t port,
                            uint32_t timeout_ms, const FlatTlsContext *context,
                            const char *peer_hostname, uint64_t *out_socket_id,
                            uint64_t *out_source_id);
#ifdef FLAT_RUNTIME_TESTING
/* Test-only deterministic two-candidate TLS connect. Ownership of stream is
 * transferred only when the call succeeds. Both candidates target loopback. */
int flat_runtime_tls_test_connect_fallback(FlatRuntime *runtime,
                            uint16_t first_port, uint16_t second_port,
                            uint32_t timeout_ms, FlatTlsStream *stream,
                            uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_tls_test_connect_fallback_addresses(FlatRuntime *runtime,
                            const char *first_host, uint16_t first_port,
                            const char *second_host, uint16_t second_port,
                            uint32_t timeout_ms, FlatTlsStream *stream,
                            uint64_t *out_socket_id, uint64_t *out_source_id);
#endif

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
/* Ensure a single runtime-owned TLS stream is attached to the accepted peer.
 * The stream is destroyed automatically with the peer. Returns 0 when an
 * attached stream is available, 1 for a non-TLS peer, and -1 on failure. */
int flat_runtime_tls_peer_stream_ensure(FlatRuntime *runtime, uint64_t socket_id,
                            size_t plaintext_limit, size_t ciphertext_limit);
/* Borrow the peer-owned stream only for the duration of callback. The callback
 * runs under the TCP registry lifetime lock and must not re-enter runtime TCP
 * APIs or scheduler operations. Returns 0 on callback, 1 if absent, -1 invalid. */
typedef int (*FlatRuntimeTlsPeerStreamFn)(FlatTlsStream *stream, void *context);
int flat_runtime_tls_peer_stream_access(FlatRuntime *runtime, uint64_t socket_id,
                            FlatRuntimeTlsPeerStreamFn callback, void *context);
/* One cooperative server-handshake step. Returns FLAT_TLS_DONE when open,
 * FLAT_TLS_WANT_IO when more ciphertext/I/O progress is required, and
 * FLAT_TLS_ERROR on failure. This function never waits or schedules a task. */
FlatTlsResult flat_runtime_tls_peer_handshake_step(FlatRuntime *runtime,
                            uint64_t socket_id);
/* Drive the server-side handshake as an internal runtime operation. Ensures
 * the peer stream exists, advances one nonblocking step, and reports the
 * exact next I/O interest. Returns 0 when OPEN, 1 when more I/O is needed,
 * and -1 on invalid peer or TLS failure. This is not a FlatL native API. */
int flat_runtime_tls_peer_handshake_drive(FlatRuntime *runtime,
                            uint64_t socket_id,
                            size_t plaintext_limit, size_t ciphertext_limit,
                            int *out_events);
/* Process one accepted-peer handshake I/O turn: feed received ciphertext,
 * advance the nonblocking handshake, drain generated ciphertext, and return
 * the next readiness interest. output_length may be zero. Returns 0 when OPEN,
 * 1 when more socket I/O is required, and -1 on fatal error. If input is
 * backpressured, the caller must retry the same input bytes on the next turn. */
int flat_runtime_tls_peer_handshake_io(FlatRuntime *runtime,
                            uint64_t socket_id,
                            const void *input, size_t input_length,
                            void *output, size_t output_capacity,
                            size_t *output_length, int *out_events);
/* Publish the accepted peer's connection/open events after its TLS stream
 * reaches OPEN. Returns 0 on first publication, 1 if already published. */
int flat_runtime_tls_peer_publish_ready(FlatRuntime *runtime, uint64_t socket_id);
/* Return the next readiness mask after a handshake step: WRITE while TLS
 * ciphertext is queued, otherwise READ. Returns 0 once handshake is open,
 * and -1 for an invalid/non-TLS peer. */
int flat_runtime_tls_peer_handshake_events(FlatRuntime *runtime,
                            uint64_t socket_id);
/* Feed/drain ciphertext for the peer-owned stream. These are bounded,
 * nonblocking primitives intended for the runtime event/native adapter. */
int flat_runtime_tls_peer_cipher_feed(FlatRuntime *runtime, uint64_t socket_id,
                            const void *data, size_t length);
int flat_runtime_tls_peer_cipher_drain(FlatRuntime *runtime, uint64_t socket_id,
                            void *buffer, size_t capacity, size_t *written);
FlatTlsState flat_runtime_tls_peer_stream_state(FlatRuntime *runtime,
                            uint64_t socket_id);
#ifdef __cplusplus
}
#endif
#endif
