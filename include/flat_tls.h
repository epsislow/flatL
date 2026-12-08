#ifndef FLAT_TLS_H
#define FLAT_TLS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTlsContext FlatTlsContext;
typedef struct FlatTlsConnection FlatTlsConnection;

typedef enum FlatTlsRole {
    FLAT_TLS_CLIENT = 1,
    FLAT_TLS_SERVER = 2
} FlatTlsRole;

typedef enum FlatTlsResult {
    FLAT_TLS_ERROR = -1,
    FLAT_TLS_WANT_IO = 0,
    FLAT_TLS_DONE = 1
} FlatTlsResult;

typedef enum FlatTlsState {
    FLAT_TLS_STATE_HANDSHAKE = 0,
    FLAT_TLS_STATE_OPEN = 1,
    FLAT_TLS_STATE_CLOSING = 2,
    FLAT_TLS_STATE_CLOSED = 3,
    FLAT_TLS_STATE_FAILED = 4
} FlatTlsState;

/* Contexts own immutable TLS policy and may be shared by connections. */
FlatTlsContext *flat_tls_client_context_create(int verify_peer,
                                                const char *ca_file);
FlatTlsContext *flat_tls_server_context_create(const char *certificate_file,
                                                const char *private_key_file,
                                                int require_client_certificate,
                                                const char *ca_file);
/* Create an independently owned handle to the same immutable policy. The
 * underlying OpenSSL context remains alive until every handle/connection is
 * released. Useful when a runtime listener takes ownership of a policy while
 * the caller keeps its own handle. */
FlatTlsContext *flat_tls_context_clone(const FlatTlsContext *context);
void flat_tls_context_destroy(FlatTlsContext *context);

/* Connections use memory BIOs: callers feed ciphertext received from TCP and
 * drain ciphertext to the existing bounded TCP send queue. No socket or I/O
 * thread is created here. */
FlatTlsConnection *flat_tls_connection_create(FlatTlsContext *context,
                                               FlatTlsRole role,
                                               const char *peer_hostname);
void flat_tls_connection_destroy(FlatTlsConnection *connection);
FlatTlsResult flat_tls_handshake(FlatTlsConnection *connection);
int flat_tls_feed_ciphertext(FlatTlsConnection *connection,
                             const void *data, size_t length);
int flat_tls_drain_ciphertext(FlatTlsConnection *connection,
                              void *buffer, size_t capacity, size_t *written);
FlatTlsResult flat_tls_write_plaintext(FlatTlsConnection *connection,
                                       const void *data, size_t length,
                                       size_t *written);
FlatTlsResult flat_tls_read_plaintext(FlatTlsConnection *connection,
                                      void *buffer, size_t capacity,
                                      size_t *read_bytes);
/* Begin/advance the TLS close_notify exchange. Nonblocking; WANT_IO is normal. */
FlatTlsResult flat_tls_shutdown(FlatTlsConnection *connection);
/* Mark transport EOF after all previously received ciphertext has been fed.
 * EOF without a peer close_notify is reported as a TLS error by subsequent I/O. */
int flat_tls_feed_eof(FlatTlsConnection *connection);
int flat_tls_shutdown_started(const FlatTlsConnection *connection);
int flat_tls_peer_close_notify_received(const FlatTlsConnection *connection);
size_t flat_tls_connection_pending_input(const FlatTlsConnection *connection);
FlatTlsState flat_tls_connection_state(const FlatTlsConnection *connection);
const char *flat_tls_connection_version(const FlatTlsConnection *connection);
const char *flat_tls_connection_cipher(const FlatTlsConnection *connection);
const char *flat_tls_last_error(const FlatTlsConnection *connection);

#ifdef __cplusplus
}
#endif
#endif
