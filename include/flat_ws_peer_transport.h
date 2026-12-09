#ifndef FLAT_WS_PEER_TRANSPORT_H
#define FLAT_WS_PEER_TRANSPORT_H

#include "flat_tls_stream.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatWsPeerTransport FlatWsPeerTransport;
typedef enum FlatWsPeerTransportKind {
    FLAT_WS_PEER_TRANSPORT_TCP = 1,
    FLAT_WS_PEER_TRANSPORT_TLS = 2
} FlatWsPeerTransportKind;

/* The transport never owns the TCP descriptor. A TLS transport takes ownership
 * of its FlatTlsStream when owns_stream is nonzero. */
FlatWsPeerTransport *flat_ws_peer_transport_tcp_create(intptr_t descriptor);
FlatWsPeerTransport *flat_ws_peer_transport_tls_create(intptr_t descriptor,
                                                        FlatTlsStream *stream,
                                                        int owns_stream);
void flat_ws_peer_transport_destroy(FlatWsPeerTransport *transport);
FlatWsPeerTransportKind flat_ws_peer_transport_kind(const FlatWsPeerTransport *transport);
intptr_t flat_ws_peer_transport_descriptor(const FlatWsPeerTransport *transport);

/* Plaintext interface used by HTTP Upgrade and RFC 6455 frame processing.
 * Read: 1=bytes, 0=would block/no plaintext, -1=fatal/closed.
 * Write: 0=all accepted, 1=bounded backpressure, -1=fatal. */
int flat_ws_peer_transport_read(FlatWsPeerTransport *transport,
                                unsigned char *buffer, size_t capacity,
                                size_t *out_read);
int flat_ws_peer_transport_write(FlatWsPeerTransport *transport,
                                 const unsigned char *data, size_t length,
                                 size_t *out_written);

/* TLS reactor hooks. They return -1 for TCP transports. Ciphertext feed uses
 * the TLS stream's bounded-input contract (0 accepted, 1 retry, -1 fatal). */
int flat_ws_peer_transport_tls_feed(FlatWsPeerTransport *transport,
                                    const void *ciphertext, size_t length);
FlatTlsResult flat_ws_peer_transport_tls_pump(FlatWsPeerTransport *transport);
int flat_ws_peer_transport_tls_drain(FlatWsPeerTransport *transport,
                                     void *buffer, size_t capacity,
                                     size_t *out_written);
size_t flat_ws_peer_transport_tls_pending_ciphertext(const FlatWsPeerTransport *transport);
FlatTlsState flat_ws_peer_transport_tls_state(const FlatWsPeerTransport *transport);
/* Begin the TLS close_notify exchange after the WebSocket CLOSE frame has
 * drained. Idempotent; returns 0 when shutdown has started, -1 on failure. */
int flat_ws_peer_transport_tls_shutdown_begin(FlatWsPeerTransport *transport);
int flat_ws_peer_transport_tls_shutdown_started(const FlatWsPeerTransport *transport);
/* Drive one nonblocking TLS socket-I/O step. During the handshake it advances
 * negotiation; after OPEN it continues ciphertext feed/pump/drain for ordinary
 * application records. readiness uses FLAT_IO_EVENT_READ/WRITE. Returns 1 when
 * TLS is OPEN, 0 while pending, and -1 on EOF or fatal TLS/socket error. */
int flat_ws_peer_transport_tls_io_step(FlatWsPeerTransport *transport,
                                       unsigned readiness,
                                       unsigned *out_events);
/* Compatibility alias for callers that only use this during handshake. */
int flat_ws_peer_transport_tls_handshake_io(FlatWsPeerTransport *transport,
                                            unsigned readiness,
                                            unsigned *out_events);

#ifdef __cplusplus
}
#endif
#endif
