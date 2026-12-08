#include "flat_tls_stream.h"

#include <stdlib.h>
#include <string.h>

#define TLS_STREAM_CHUNK 16384u
#define TLS_STREAM_OVERHEAD 512u

struct FlatTlsStream {
    FlatTlsConnection *connection;
    unsigned char *plain;
    unsigned char *cipher;
    size_t plain_capacity, cipher_capacity;
    size_t plain_offset, plain_length;
    size_t cipher_offset, cipher_length;
    char error[192];
};

static size_t queue_free(size_t capacity, size_t offset, size_t length) {
    (void)offset;
    return capacity - length;
}

static void queue_compact(unsigned char *buffer, size_t *offset, size_t *length) {
    if (*offset && *length) memmove(buffer, buffer + *offset, *length);
    *offset = 0;
}

static int queue_append(unsigned char *buffer, size_t capacity,
                        size_t *offset, size_t *length,
                        const void *data, size_t count) {
    if (count > capacity - *length) return -1;
    if (*offset + *length + count > capacity)
        queue_compact(buffer, offset, length);
    if (count) memcpy(buffer + *offset + *length, data, count);
    *length += count;
    return 0;
}

static int stream_collect_cipher(FlatTlsStream *stream) {
    unsigned char chunk[TLS_STREAM_CHUNK];
    size_t free_bytes = queue_free(stream->cipher_capacity,
                                   stream->cipher_offset, stream->cipher_length);
    while (free_bytes) {
        size_t written = 0;
        size_t amount = free_bytes < sizeof chunk ? free_bytes : sizeof chunk;
        if (flat_tls_drain_ciphertext(stream->connection, chunk, amount, &written) != 0)
            return -1;
        if (!written) break;
        if (queue_append(stream->cipher, stream->cipher_capacity,
                         &stream->cipher_offset, &stream->cipher_length,
                         chunk, written) != 0) return -1;
        free_bytes -= written;
    }
    return 0;
}

FlatTlsStream *flat_tls_stream_create(FlatTlsContext *context, FlatTlsRole role,
                                     const char *peer_hostname,
                                     size_t plaintext_limit,
                                     size_t ciphertext_limit) {
    FlatTlsStream *stream;
    if (!context || plaintext_limit < TLS_STREAM_CHUNK ||
        ciphertext_limit < TLS_STREAM_CHUNK + TLS_STREAM_OVERHEAD) return NULL;
    stream = (FlatTlsStream *)calloc(1, sizeof *stream);
    if (!stream) return NULL;
    stream->plain = (unsigned char *)malloc(plaintext_limit);
    stream->cipher = (unsigned char *)malloc(ciphertext_limit);
    stream->connection = flat_tls_connection_create(context, role, peer_hostname);
    if (!stream->plain || !stream->cipher || !stream->connection) {
        flat_tls_stream_destroy(stream);
        return NULL;
    }
    stream->plain_capacity = plaintext_limit;
    stream->cipher_capacity = ciphertext_limit;
    return stream;
}

FlatTlsStream *flat_tls_client_stream_create(FlatTlsContext *context,
                                     const char *peer_hostname,
                                     size_t plaintext_limit,
                                     size_t ciphertext_limit) {
    if (!peer_hostname || !*peer_hostname) return NULL;
    return flat_tls_stream_create(context, FLAT_TLS_CLIENT, peer_hostname,
                                  plaintext_limit, ciphertext_limit);
}

void flat_tls_stream_destroy(FlatTlsStream *stream) {
    if (!stream) return;
    flat_tls_connection_destroy(stream->connection);
    free(stream->plain);
    free(stream->cipher);
    free(stream);
}

int flat_tls_stream_feed(FlatTlsStream *stream, const void *data, size_t length) {
    size_t pending;
    if (!stream || (!data && length)) return -1;
    pending = flat_tls_connection_pending_input(stream->connection);
    if (length > stream->cipher_capacity || pending > stream->cipher_capacity - length)
        return 1; /* bounded encrypted-input backpressure; retry after pump */
    if (flat_tls_feed_ciphertext(stream->connection, data, length) != 0) return -1;
    return 0;
}

FlatTlsResult flat_tls_stream_pump(FlatTlsStream *stream) {
    FlatTlsResult result;
    unsigned pass;
    unsigned char chunk[TLS_STREAM_CHUNK];
    if (!stream) return FLAT_TLS_ERROR;
    if (flat_tls_stream_state(stream) == FLAT_TLS_STATE_FAILED) return FLAT_TLS_ERROR;
    for (pass = 0; pass < 8; ++pass) {
        FlatTlsState state = flat_tls_stream_state(stream);
        if (state == FLAT_TLS_STATE_CLOSED) return FLAT_TLS_DONE;
        if (state == FLAT_TLS_STATE_HANDSHAKE) {
            result = flat_tls_handshake(stream->connection);
            if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
            if (result != FLAT_TLS_DONE) return result;
            continue;
        }
        if (state == FLAT_TLS_STATE_CLOSING) {
            if (!flat_tls_shutdown_started(stream->connection))
                return FLAT_TLS_DONE; /* peer half-closed; local writes remain available */
            if (flat_tls_peer_close_notify_received(stream->connection)) {
                result = flat_tls_shutdown(stream->connection);
                if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
                return result;
            }
            {
                size_t free_bytes = queue_free(stream->plain_capacity,
                                               stream->plain_offset, stream->plain_length);
                size_t read_bytes = 0;
                if (!free_bytes) return FLAT_TLS_WANT_IO;
                if (free_bytes > sizeof chunk) free_bytes = sizeof chunk;
                result = flat_tls_read_plaintext(stream->connection, chunk, free_bytes,
                                                 &read_bytes);
                if (read_bytes && queue_append(stream->plain, stream->plain_capacity,
                        &stream->plain_offset, &stream->plain_length, chunk, read_bytes) != 0)
                    return FLAT_TLS_ERROR;
                if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
                if (result == FLAT_TLS_ERROR) return result;
                if (flat_tls_peer_close_notify_received(stream->connection)) continue;
                if (result == FLAT_TLS_WANT_IO) return result;
                if (!read_bytes) return FLAT_TLS_DONE;
            }
            continue;
        }
        {
            size_t free_bytes = queue_free(stream->plain_capacity,
                                           stream->plain_offset, stream->plain_length);
            size_t read_bytes = 0;
            if (!free_bytes) return FLAT_TLS_WANT_IO;
            if (free_bytes > sizeof chunk) free_bytes = sizeof chunk;
            result = flat_tls_read_plaintext(stream->connection, chunk, free_bytes,
                                             &read_bytes);
            if (read_bytes && queue_append(stream->plain, stream->plain_capacity,
                    &stream->plain_offset, &stream->plain_length, chunk, read_bytes) != 0)
                return FLAT_TLS_ERROR;
            if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
            if (result == FLAT_TLS_WANT_IO) return FLAT_TLS_DONE;
            if (result == FLAT_TLS_ERROR) return result;
            if (flat_tls_stream_state(stream) == FLAT_TLS_STATE_CLOSING) continue;
            if (!read_bytes) return FLAT_TLS_DONE;
        }
    }
    return FLAT_TLS_WANT_IO;
}

FlatTlsResult flat_tls_stream_shutdown(FlatTlsStream *stream) {
    FlatTlsResult result;
    if (!stream) return FLAT_TLS_ERROR;
    if (flat_tls_stream_state(stream) == FLAT_TLS_STATE_HANDSHAKE ||
        flat_tls_stream_state(stream) == FLAT_TLS_STATE_FAILED)
        return FLAT_TLS_ERROR;
    result = flat_tls_shutdown(stream->connection);
    if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
    return result;
}

int flat_tls_stream_feed_eof(FlatTlsStream *stream) {
    if (!stream) return -1;
    return flat_tls_feed_eof(stream->connection);
}

int flat_tls_stream_peer_closed(const FlatTlsStream *stream) {
    return stream ? flat_tls_peer_close_notify_received(stream->connection) : 0;
}

FlatTlsResult flat_tls_stream_write(FlatTlsStream *stream, const void *data,
                                    size_t length, size_t *written) {
    size_t free_bytes, chunk;
    FlatTlsResult result;
    if (written) *written = 0;
    if (!stream || !written || (!data && length) ||
        (flat_tls_stream_state(stream) != FLAT_TLS_STATE_OPEN &&
         !(flat_tls_stream_state(stream) == FLAT_TLS_STATE_CLOSING &&
           flat_tls_peer_close_notify_received(stream->connection) &&
           !flat_tls_shutdown_started(stream->connection)))) return FLAT_TLS_ERROR;
    free_bytes = queue_free(stream->cipher_capacity,
                            stream->cipher_offset, stream->cipher_length);
    if (free_bytes <= TLS_STREAM_OVERHEAD) return FLAT_TLS_WANT_IO;
    chunk = length;
    if (chunk > TLS_STREAM_CHUNK) chunk = TLS_STREAM_CHUNK;
    if (chunk > free_bytes - TLS_STREAM_OVERHEAD)
        chunk = free_bytes - TLS_STREAM_OVERHEAD;
    if (!chunk && length) return FLAT_TLS_WANT_IO;
    result = flat_tls_write_plaintext(stream->connection, data, chunk, written);
    if (stream_collect_cipher(stream) != 0) return FLAT_TLS_ERROR;
    return result;
}

static int queue_drain(unsigned char *buffer, size_t *offset, size_t *length,
                       void *out, size_t capacity, size_t *written) {
    size_t count;
    if (written) *written = 0;
    if (!buffer || !out || !capacity || !written) return -1;
    count = *length < capacity ? *length : capacity;
    if (count) memcpy(out, buffer + *offset, count);
    *offset += count;
    *length -= count;
    if (!*length) *offset = 0;
    *written = count;
    return 0;
}

int flat_tls_stream_read(FlatTlsStream *stream, void *buffer, size_t capacity,
                         size_t *read_bytes) {
    if (!stream) return -1;
    return queue_drain(stream->plain, &stream->plain_offset, &stream->plain_length,
                       buffer, capacity, read_bytes);
}
int flat_tls_stream_drain(FlatTlsStream *stream, void *buffer, size_t capacity,
                          size_t *written) {
    if (!stream) return -1;
    return queue_drain(stream->cipher, &stream->cipher_offset, &stream->cipher_length,
                       buffer, capacity, written);
}
size_t flat_tls_stream_pending_ciphertext(const FlatTlsStream *stream) {
    return stream ? stream->cipher_length : 0;
}
size_t flat_tls_stream_pending_plaintext(const FlatTlsStream *stream) {
    return stream ? stream->plain_length : 0;
}
FlatTlsState flat_tls_stream_state(const FlatTlsStream *stream) {
    return stream ? flat_tls_connection_state(stream->connection) : FLAT_TLS_STATE_FAILED;
}
const char *flat_tls_stream_last_error(const FlatTlsStream *stream) {
    return stream ? flat_tls_last_error(stream->connection) : NULL;
}
