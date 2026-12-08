#include "flat_tls_tcp_bridge.h"
#include <stdlib.h>
#include <string.h>

#define BRIDGE_CHUNK 16384u
struct FlatTlsTcpBridge {
    FlatTlsStream *stream;
    FlatTlsTcpEnqueueCipher enqueue_cipher;
    FlatTlsTcpDeliverPlain deliver_plain;
    FlatTlsTcpHandshakeReady handshake_ready;
    void *context;
    int open_notified;
    unsigned char *cipher_pending, *plain_pending;
    size_t limit, cipher_length, plain_length;
};

FlatTlsTcpBridge *flat_tls_tcp_bridge_create_ex(FlatTlsStream *stream,
        FlatTlsTcpEnqueueCipher enqueue_cipher, FlatTlsTcpDeliverPlain deliver_plain,
        FlatTlsTcpHandshakeReady handshake_ready, void *context, size_t pending_limit) {
    FlatTlsTcpBridge *b;
    if (!stream || !enqueue_cipher || !deliver_plain || pending_limit < BRIDGE_CHUNK) return NULL;
    b = (FlatTlsTcpBridge *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->cipher_pending = (unsigned char *)malloc(pending_limit);
    b->plain_pending = (unsigned char *)malloc(pending_limit);
    if (!b->cipher_pending || !b->plain_pending) {
        free(b->cipher_pending); free(b->plain_pending); free(b); return NULL;
    }
    b->stream = stream; b->enqueue_cipher = enqueue_cipher;
    b->deliver_plain = deliver_plain; b->handshake_ready = handshake_ready;
    b->context = context; b->limit = pending_limit;
    return b;
}
FlatTlsTcpBridge *flat_tls_tcp_bridge_create(FlatTlsStream *stream,
        FlatTlsTcpEnqueueCipher enqueue_cipher, FlatTlsTcpDeliverPlain deliver_plain,
        void *context, size_t pending_limit) {
    return flat_tls_tcp_bridge_create_ex(stream, enqueue_cipher, deliver_plain,
                                         NULL, context, pending_limit);
}
int flat_tls_tcp_bridge_is_open(const FlatTlsTcpBridge *b) {
    return b && b->open_notified;
}
void flat_tls_tcp_bridge_destroy(FlatTlsTcpBridge *b) {
    if (!b) return;
    free(b->cipher_pending); free(b->plain_pending); free(b);
}
static FlatTlsResult bridge_flush_cipher(FlatTlsTcpBridge *b) {
    while (b->cipher_length) {
        int rc = b->enqueue_cipher(b->context, b->cipher_pending, b->cipher_length);
        if (rc > 0) return FLAT_TLS_WANT_IO;
        if (rc < 0) return FLAT_TLS_ERROR;
        b->cipher_length = 0;
    }
    for (;;) {
        size_t n = 0;
        if (flat_tls_stream_drain(b->stream, b->cipher_pending, b->limit, &n) != 0)
            return FLAT_TLS_ERROR;
        if (!n) break;
        b->cipher_length = n;
        {
            int rc = b->enqueue_cipher(b->context, b->cipher_pending, n);
            if (rc > 0) return FLAT_TLS_WANT_IO;
            if (rc < 0) return FLAT_TLS_ERROR;
        }
        b->cipher_length = 0;
    }
    return FLAT_TLS_DONE;
}
static FlatTlsResult bridge_flush_plain(FlatTlsTcpBridge *b) {
    if (b->plain_length) {
        int rc = b->deliver_plain(b->context, b->plain_pending, b->plain_length);
        if (rc > 0) return FLAT_TLS_WANT_IO;
        if (rc < 0) return FLAT_TLS_ERROR;
        b->plain_length = 0;
    }
    if (b->limit < BRIDGE_CHUNK) return FLAT_TLS_ERROR;
    if (flat_tls_stream_read(b->stream, b->plain_pending, b->limit, &b->plain_length) != 0)
        return FLAT_TLS_ERROR;
    if (!b->plain_length) return FLAT_TLS_DONE;
    {
        int rc = b->deliver_plain(b->context, b->plain_pending, b->plain_length);
        if (rc > 0) return FLAT_TLS_WANT_IO;
        if (rc < 0) return FLAT_TLS_ERROR;
        b->plain_length = 0;
    }
    return FLAT_TLS_DONE;
}
FlatTlsResult flat_tls_tcp_bridge_pump(FlatTlsTcpBridge *b) {
    FlatTlsResult tls, cipher, plain;
    if (!b) return FLAT_TLS_ERROR;
    cipher = bridge_flush_cipher(b);
    if (cipher == FLAT_TLS_ERROR) return cipher;
    tls = flat_tls_stream_pump(b->stream);
    cipher = bridge_flush_cipher(b);
    if (cipher == FLAT_TLS_ERROR || tls == FLAT_TLS_ERROR) return FLAT_TLS_ERROR;
    if (!b->open_notified && flat_tls_stream_state(b->stream) == FLAT_TLS_STATE_OPEN) {
        if (b->handshake_ready && b->handshake_ready(b->context) != 0)
            return FLAT_TLS_ERROR;
        b->open_notified = 1;
    }
    plain = bridge_flush_plain(b);
    if (plain == FLAT_TLS_ERROR) return plain;
    if (cipher == FLAT_TLS_WANT_IO || plain == FLAT_TLS_WANT_IO || tls == FLAT_TLS_WANT_IO)
        return FLAT_TLS_WANT_IO;
    return tls;
}
int flat_tls_tcp_bridge_receive(FlatTlsTcpBridge *b, const void *data, size_t length) {
    int rc;
    if (!b) return -1;
    rc = flat_tls_stream_feed(b->stream, data, length);
    if (rc != 0) return rc;
    return flat_tls_tcp_bridge_pump(b) == FLAT_TLS_ERROR ? -1 : 0;
}
FlatTlsResult flat_tls_tcp_bridge_send(FlatTlsTcpBridge *b,
        const void *data, size_t length, size_t *accepted) {
    FlatTlsResult rc;
    if (accepted) *accepted = 0;
    if (!b || !accepted) return FLAT_TLS_ERROR;
    rc = flat_tls_stream_write(b->stream, data, length, accepted);
    if (rc == FLAT_TLS_ERROR) return rc;
    if (flat_tls_tcp_bridge_pump(b) == FLAT_TLS_ERROR) return FLAT_TLS_ERROR;
    return rc;
}
FlatTlsState flat_tls_tcp_bridge_state(const FlatTlsTcpBridge *b) {
    return b ? flat_tls_stream_state(b->stream) : FLAT_TLS_STATE_FAILED;
}
