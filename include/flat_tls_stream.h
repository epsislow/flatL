#ifndef FLAT_TLS_STREAM_H
#define FLAT_TLS_STREAM_H

#include "flat_tls.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTlsStream FlatTlsStream;

/* Bounded, nonblocking adapter between the TLS Memory-BIO engine and a TCP
 * event loop. It owns the TLS connection, but never owns or accesses a socket.
 * A caller feeds received ciphertext, drains outgoing ciphertext, and drains
 * decrypted plaintext from its event/task context. */
FlatTlsStream *flat_tls_stream_create(FlatTlsContext *context, FlatTlsRole role,
                                     const char *peer_hostname,
                                     size_t plaintext_limit,
                                     size_t ciphertext_limit);
/* Create a client-role stream with SNI and certificate hostname verification
 * bound to peer_hostname. Verification policy and trust roots come from context.
 * The handshake remains nonblocking and is advanced with flat_tls_stream_pump(). */
FlatTlsStream *flat_tls_client_stream_create(FlatTlsContext *context,
                                     const char *peer_hostname,
                                     size_t plaintext_limit,
                                     size_t ciphertext_limit);
void flat_tls_stream_destroy(FlatTlsStream *stream);

/* Feed one arbitrary TCP receive chunk. TCP chunk boundaries have no TLS
 * significance. Returns 0 accepted, 1 bounded-input backpressure (retry the
 * same bytes after pumping), or -1 on a fatal TLS/queue error. */
int flat_tls_stream_feed(FlatTlsStream *stream, const void *data, size_t length);
/* Advance handshake/decryption without blocking. WANT_IO is normal. */
FlatTlsResult flat_tls_stream_pump(FlatTlsStream *stream);
/* Start a graceful TLS shutdown; generated close_notify bytes are available
 * through drain(). Further application writes are rejected. */
FlatTlsResult flat_tls_stream_shutdown(FlatTlsStream *stream);
/* Signal TCP EOF after feeding all bytes read before EOF. */
int flat_tls_stream_feed_eof(FlatTlsStream *stream);
/* True after an authenticated peer close_notify (read half closed). */
int flat_tls_stream_peer_closed(const FlatTlsStream *stream);
/* Queue plaintext for encryption. Returns DONE, WANT_IO (bounded backpressure),
 * or ERROR. Partial writes are reported through written. */
FlatTlsResult flat_tls_stream_write(FlatTlsStream *stream, const void *data,
                                    size_t length, size_t *written);
/* Drain queued application plaintext / encrypted TCP bytes. */
int flat_tls_stream_read(FlatTlsStream *stream, void *buffer, size_t capacity,
                         size_t *read_bytes);
int flat_tls_stream_drain(FlatTlsStream *stream, void *buffer, size_t capacity,
                          size_t *written);
size_t flat_tls_stream_pending_ciphertext(const FlatTlsStream *stream);
/* Number of decrypted application bytes waiting for the runtime to publish. */
size_t flat_tls_stream_pending_plaintext(const FlatTlsStream *stream);
FlatTlsState flat_tls_stream_state(const FlatTlsStream *stream);
const char *flat_tls_stream_last_error(const FlatTlsStream *stream);

#ifdef __cplusplus
}
#endif
#endif
