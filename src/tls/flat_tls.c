#include "flat_tls.h"

#include <openssl/err.h>
#include <limits.h>
#include <stdio.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <stdlib.h>
#include <string.h>

struct FlatTlsContext {
    SSL_CTX *ssl;
    FlatTlsRole role;
};

struct FlatTlsConnection {
    SSL *ssl;
    BIO *read_bio;
    BIO *write_bio;
    FlatTlsState state;
    int shutdown_started;
    int peer_close_notify_received;
    char error[256];
};

static void tls_error(char *out, size_t capacity, const char *fallback) {
    unsigned long code;
    const char *reason = NULL;
    if (!out || !capacity) return;
    code = ERR_get_error();
    if (code) reason = ERR_reason_error_string(code);
    if (reason) snprintf(out, capacity, "%s", reason);
    else snprintf(out, capacity, "%s", fallback ? fallback : "tls.error");
}

static SSL_CTX *tls_context_base(void) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    if (!ctx) return NULL;
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
        SSL_CTX_free(ctx);
        return NULL;
    }
    SSL_CTX_set_options(ctx, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE |
                          SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    return ctx;
}

FlatTlsContext *flat_tls_client_context_create(int verify_peer,
                                                const char *ca_file) {
    FlatTlsContext *context;
    SSL_CTX *ssl = tls_context_base();
    if (!ssl) return NULL;
    if (verify_peer) {
        SSL_CTX_set_verify(ssl, SSL_VERIFY_PEER, NULL);
        if (ca_file && *ca_file) {
            if (SSL_CTX_load_verify_locations(ssl, ca_file, NULL) != 1) {
                SSL_CTX_free(ssl);
                return NULL;
            }
        } else if (SSL_CTX_set_default_verify_paths(ssl) != 1) {
            SSL_CTX_free(ssl);
            return NULL;
        }
    } else {
        SSL_CTX_set_verify(ssl, SSL_VERIFY_NONE, NULL);
    }
    context = (FlatTlsContext *)calloc(1, sizeof *context);
    if (!context) { SSL_CTX_free(ssl); return NULL; }
    context->ssl = ssl;
    context->role = FLAT_TLS_CLIENT;
    return context;
}

FlatTlsContext *flat_tls_server_context_create(const char *certificate_file,
                                                const char *private_key_file,
                                                int require_client_certificate,
                                                const char *ca_file) {
    FlatTlsContext *context;
    SSL_CTX *ssl = tls_context_base();
    int verify_mode = require_client_certificate
        ? SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT
        : SSL_VERIFY_NONE;
    if (!ssl) return NULL;
    if (!certificate_file || !*certificate_file || !private_key_file ||
        !*private_key_file ||
        SSL_CTX_use_certificate_chain_file(ssl, certificate_file) != 1 ||
        SSL_CTX_use_PrivateKey_file(ssl, private_key_file, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ssl) != 1) {
        SSL_CTX_free(ssl);
        return NULL;
    }
    if (require_client_certificate) {
        if (!ca_file || !*ca_file ||
            SSL_CTX_load_verify_locations(ssl, ca_file, NULL) != 1) {
            SSL_CTX_free(ssl);
            return NULL;
        }
    }
    SSL_CTX_set_verify(ssl, verify_mode, NULL);
    context = (FlatTlsContext *)calloc(1, sizeof *context);
    if (!context) { SSL_CTX_free(ssl); return NULL; }
    context->ssl = ssl;
    context->role = FLAT_TLS_SERVER;
    return context;
}

FlatTlsContext *flat_tls_context_clone(const FlatTlsContext *context) {
    FlatTlsContext *copy;
    if (!context || !context->ssl || SSL_CTX_up_ref(context->ssl) != 1)
        return NULL;
    copy = (FlatTlsContext *)calloc(1, sizeof *copy);
    if (!copy) {
        SSL_CTX_free(context->ssl);
        return NULL;
    }
    copy->ssl = context->ssl;
    copy->role = context->role;
    return copy;
}

void flat_tls_context_destroy(FlatTlsContext *context) {
    if (!context) return;
    SSL_CTX_free(context->ssl);
    free(context);
}

FlatTlsConnection *flat_tls_connection_create(FlatTlsContext *context,
                                               FlatTlsRole role,
                                               const char *peer_hostname) {
    FlatTlsConnection *connection;
    BIO *rbio, *wbio;
    if (!context || !context->ssl || context->role != role) return NULL;
    connection = (FlatTlsConnection *)calloc(1, sizeof *connection);
    if (!connection) return NULL;
    connection->ssl = SSL_new(context->ssl);
    rbio = BIO_new(BIO_s_mem());
    wbio = BIO_new(BIO_s_mem());
    if (!connection->ssl || !rbio || !wbio) {
        SSL_free(connection->ssl);
        BIO_free(rbio);
        BIO_free(wbio);
        free(connection);
        return NULL;
    }
    BIO_set_mem_eof_return(rbio, -1);
    BIO_set_mem_eof_return(wbio, -1);
    connection->read_bio = rbio;
    connection->write_bio = wbio;
    SSL_set_bio(connection->ssl, rbio, wbio);
    if (role == FLAT_TLS_SERVER) {
        SSL_set_accept_state(connection->ssl);
    } else {
        SSL_set_connect_state(connection->ssl);
        if (peer_hostname && *peer_hostname) {
            if (SSL_set_tlsext_host_name(connection->ssl, peer_hostname) != 1) {
                SSL_free(connection->ssl);
                free(connection);
                return NULL;
            }
            if (SSL_get_verify_mode(connection->ssl) != SSL_VERIFY_NONE) {
#if OPENSSL_VERSION_NUMBER >= 0x40000000L
                X509_VERIFY_PARAM *verify_param = SSL_get0_param(connection->ssl);
                int identity_ok =
                    X509_VERIFY_PARAM_set1_ip_asc(verify_param, peer_hostname) == 1 ||
                    SSL_set1_dnsname(connection->ssl, peer_hostname) == 1;
#else
                int identity_ok = SSL_set1_host(connection->ssl, peer_hostname) == 1;
#endif
                if (!identity_ok) {
                    SSL_free(connection->ssl);
                    free(connection);
                    return NULL;
                }
            }
        }
    }
    connection->state = FLAT_TLS_STATE_HANDSHAKE;
    return connection;
}

void flat_tls_connection_destroy(FlatTlsConnection *connection) {
    if (!connection) return;
    SSL_free(connection->ssl); /* SSL owns both BIOs after SSL_set_bio(). */
    free(connection);
}

static FlatTlsResult tls_map_result(FlatTlsConnection *connection, int rc,
                                    const char *operation) {
    int error = SSL_get_error(connection->ssl, rc);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
        return FLAT_TLS_WANT_IO;
    if (error == SSL_ERROR_ZERO_RETURN) {
        connection->peer_close_notify_received = 1;
        connection->state = FLAT_TLS_STATE_CLOSING;
        return FLAT_TLS_DONE;
    }
    connection->state = FLAT_TLS_STATE_FAILED;
    tls_error(connection->error, sizeof connection->error, operation);
    return FLAT_TLS_ERROR;
}

FlatTlsResult flat_tls_handshake(FlatTlsConnection *connection) {
    int rc;
    if (!connection || !connection->ssl ||
        connection->state == FLAT_TLS_STATE_FAILED ||
        connection->state >= FLAT_TLS_STATE_CLOSING) return FLAT_TLS_ERROR;
    if (connection->state == FLAT_TLS_STATE_OPEN) return FLAT_TLS_DONE;
    ERR_clear_error();
    rc = SSL_do_handshake(connection->ssl);
    if (rc == 1) { connection->state = FLAT_TLS_STATE_OPEN; return FLAT_TLS_DONE; }
    return tls_map_result(connection, rc, "tls.handshake");
}

int flat_tls_feed_ciphertext(FlatTlsConnection *connection,
                             const void *data, size_t length) {
    size_t offset = 0;
    if (!connection || !connection->ssl || (!data && length) ||
        connection->state == FLAT_TLS_STATE_FAILED || length > (size_t)INT_MAX)
        return -1;
    while (offset < length) {
        int n = BIO_write(connection->read_bio,
                          (const unsigned char *)data + offset,
                          (int)(length - offset));
        if (n <= 0) return -1;
        offset += (size_t)n;
    }
    return 0;
}

int flat_tls_drain_ciphertext(FlatTlsConnection *connection,
                              void *buffer, size_t capacity, size_t *written) {
    int n;
    if (written) *written = 0;
    if (!connection || !connection->ssl || !buffer || !capacity || !written ||
        capacity > (size_t)INT_MAX) return -1;
    n = BIO_read(connection->write_bio, buffer, (int)capacity);
    if (n <= 0) {
        if (BIO_should_retry(connection->write_bio)) return 0;
        return 0;
    }
    *written = (size_t)n;
    return 0;
}

FlatTlsResult flat_tls_write_plaintext(FlatTlsConnection *connection,
                                       const void *data, size_t length,
                                       size_t *written) {
    size_t n = 0;
    int rc;
    if (written) *written = 0;
    if (!connection || !connection->ssl || !written || (!data && length) ||
        (connection->state != FLAT_TLS_STATE_OPEN &&
         !(connection->state == FLAT_TLS_STATE_CLOSING &&
           connection->peer_close_notify_received && !connection->shutdown_started)))
        return FLAT_TLS_ERROR;
    ERR_clear_error();
    rc = SSL_write_ex(connection->ssl, data, length, &n);
    if (rc == 1) { *written = n; return FLAT_TLS_DONE; }
    return tls_map_result(connection, rc, "tls.write");
}

FlatTlsResult flat_tls_read_plaintext(FlatTlsConnection *connection,
                                      void *buffer, size_t capacity,
                                      size_t *read_bytes) {
    size_t n = 0;
    int rc;
    if (read_bytes) *read_bytes = 0;
    if (!connection || !connection->ssl || !buffer || !capacity || !read_bytes ||
        (connection->state != FLAT_TLS_STATE_OPEN &&
         !(connection->state == FLAT_TLS_STATE_CLOSING &&
           connection->shutdown_started && !connection->peer_close_notify_received)))
        return FLAT_TLS_ERROR;
    ERR_clear_error();
    rc = SSL_read_ex(connection->ssl, buffer, capacity, &n);
    if (rc == 1) { *read_bytes = n; return FLAT_TLS_DONE; }
    return tls_map_result(connection, rc, "tls.read");
}

FlatTlsResult flat_tls_shutdown(FlatTlsConnection *connection) {
    int rc;
    if (!connection || !connection->ssl ||
        connection->state == FLAT_TLS_STATE_FAILED ||
        connection->state == FLAT_TLS_STATE_HANDSHAKE)
        return FLAT_TLS_ERROR;
    if (connection->state == FLAT_TLS_STATE_CLOSED) return FLAT_TLS_DONE;
    connection->shutdown_started = 1;
    ERR_clear_error();
    rc = SSL_shutdown(connection->ssl);
    if (rc == 1) {
        connection->state = FLAT_TLS_STATE_CLOSED;
        return FLAT_TLS_DONE;
    }
    if (rc == 0) {
        connection->state = FLAT_TLS_STATE_CLOSING;
        return FLAT_TLS_WANT_IO; /* local close_notify sent; await peer notify */
    }
    connection->state = FLAT_TLS_STATE_CLOSING;
    return tls_map_result(connection, rc, "tls.shutdown");
}

int flat_tls_feed_eof(FlatTlsConnection *connection) {
    if (!connection || !connection->read_bio ||
        connection->state == FLAT_TLS_STATE_FAILED) return -1;
    BIO_set_mem_eof_return(connection->read_bio, 0);
    return 0;
}

int flat_tls_shutdown_started(const FlatTlsConnection *connection) {
    return connection ? connection->shutdown_started : 0;
}

int flat_tls_peer_close_notify_received(const FlatTlsConnection *connection) {
    return connection ? connection->peer_close_notify_received : 0;
}

size_t flat_tls_connection_pending_input(const FlatTlsConnection *connection) {
    if (!connection || !connection->read_bio) return 0;
    return (size_t)BIO_ctrl_pending(connection->read_bio);
}

FlatTlsState flat_tls_connection_state(const FlatTlsConnection *connection) {
    return connection ? connection->state : FLAT_TLS_STATE_FAILED;
}
const char *flat_tls_connection_version(const FlatTlsConnection *connection) {
    return connection && connection->ssl && connection->state == FLAT_TLS_STATE_OPEN
        ? SSL_get_version(connection->ssl) : NULL;
}
const char *flat_tls_connection_cipher(const FlatTlsConnection *connection) {
    const SSL_CIPHER *cipher;
    if (!connection || !connection->ssl || connection->state != FLAT_TLS_STATE_OPEN)
        return NULL;
    cipher = SSL_get_current_cipher(connection->ssl);
    return cipher ? SSL_CIPHER_get_name(cipher) : NULL;
}
const char *flat_tls_last_error(const FlatTlsConnection *connection) {
    return connection && connection->error[0] ? connection->error : NULL;
}
