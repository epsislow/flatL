#ifndef FLAT_TLS_TCP_BRIDGE_H
#define FLAT_TLS_TCP_BRIDGE_H

#include "flat_tls_stream.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTlsTcpBridge FlatTlsTcpBridge;
/* Callbacks return 0 when the complete buffer is accepted, 1 for bounded
 * backpressure (the bridge retains it and retries), and -1 for fatal failure. */
typedef int (*FlatTlsTcpEnqueueCipher)(void *context, const void *data, size_t length);
typedef int (*FlatTlsTcpDeliverPlain)(void *context, const void *data, size_t length);
/* Called exactly once, after the TLS handshake has reached OPEN. */
typedef int (*FlatTlsTcpHandshakeReady)(void *context);

FlatTlsTcpBridge *flat_tls_tcp_bridge_create(FlatTlsStream *stream,
        FlatTlsTcpEnqueueCipher enqueue_cipher, FlatTlsTcpDeliverPlain deliver_plain,
        void *context, size_t pending_limit);
/* Extended constructor with an optional one-shot handshake-ready callback. */
FlatTlsTcpBridge *flat_tls_tcp_bridge_create_ex(FlatTlsStream *stream,
        FlatTlsTcpEnqueueCipher enqueue_cipher, FlatTlsTcpDeliverPlain deliver_plain,
        FlatTlsTcpHandshakeReady handshake_ready, void *context, size_t pending_limit);
/* True only after the handshake-ready callback has completed successfully. */
int flat_tls_tcp_bridge_is_open(const FlatTlsTcpBridge *bridge);
void flat_tls_tcp_bridge_destroy(FlatTlsTcpBridge *bridge);
/* Feed one ciphertext chunk received from TCP. 1 means retry after progress. */
int flat_tls_tcp_bridge_receive(FlatTlsTcpBridge *bridge, const void *data, size_t length);
/* Queue application plaintext for encryption. Returns TLS result semantics. */
FlatTlsResult flat_tls_tcp_bridge_send(FlatTlsTcpBridge *bridge,
        const void *data, size_t length, size_t *accepted);
/* Retry retained output and advance TLS after writable/queue-consumed signals. */
FlatTlsResult flat_tls_tcp_bridge_pump(FlatTlsTcpBridge *bridge);
FlatTlsState flat_tls_tcp_bridge_state(const FlatTlsTcpBridge *bridge);

#ifdef __cplusplus
}
#endif
#endif
