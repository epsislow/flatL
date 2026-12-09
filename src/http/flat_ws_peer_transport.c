#include "flat_ws_peer_transport.h"
#include "flat_ws_server_transport.h"
#include "flat_ws_server_frames_internal.h"
#include "flat_io_reactor.h"
#include <stdlib.h>
#include <string.h>
#ifndef FLAT_WITH_TLS
#define FLAT_WITH_TLS 0
#endif

struct FlatWsPeerTransport {
    FlatWsPeerTransportKind kind;
    intptr_t descriptor;
    FlatTlsStream *tls;
    int owns_tls;
#if FLAT_WITH_TLS
    unsigned char handshake_input[16384];
    size_t handshake_input_length;
    unsigned char handshake_output[32768];
    size_t handshake_output_offset;
    size_t handshake_output_length;
#endif
};

static FlatWsPeerTransport *transport_create(intptr_t descriptor) {
    FlatWsPeerTransport *transport;
    if (descriptor == (intptr_t)-1) return NULL;
    transport = (FlatWsPeerTransport *)calloc(1, sizeof *transport);
    if (!transport) return NULL;
    transport->descriptor = descriptor;
    return transport;
}

FlatWsPeerTransport *flat_ws_peer_transport_tcp_create(intptr_t descriptor) {
    FlatWsPeerTransport *transport = transport_create(descriptor);
    if (transport) transport->kind = FLAT_WS_PEER_TRANSPORT_TCP;
    return transport;
}

FlatWsPeerTransport *flat_ws_peer_transport_tls_create(intptr_t descriptor,
                                                        FlatTlsStream *stream,
                                                        int owns_stream) {
#if !FLAT_WITH_TLS
    (void)descriptor; (void)stream; (void)owns_stream;
    return NULL;
#else
    FlatWsPeerTransport *transport;
    if (!stream) return NULL;
    transport = transport_create(descriptor);
    if (!transport) return NULL;
    transport->kind = FLAT_WS_PEER_TRANSPORT_TLS;
    transport->tls = stream;
    transport->owns_tls = owns_stream != 0;
    return transport;
#endif
}

void flat_ws_peer_transport_destroy(FlatWsPeerTransport *transport) {
    if (!transport) return;
#if FLAT_WITH_TLS
    if (transport->owns_tls) flat_tls_stream_destroy(transport->tls);
#endif
    free(transport);
}

FlatWsPeerTransportKind flat_ws_peer_transport_kind(const FlatWsPeerTransport *transport) {
    return transport ? transport->kind : 0;
}

intptr_t flat_ws_peer_transport_descriptor(const FlatWsPeerTransport *transport) {
    return transport ? transport->descriptor : (intptr_t)-1;
}

int flat_ws_peer_transport_read(FlatWsPeerTransport *transport,
                                unsigned char *buffer, size_t capacity,
                                size_t *out_read) {
    if (out_read) *out_read = 0;
    if (!transport || !buffer || !capacity || !out_read) return -1;
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TCP)
        return flat_ws_server_peer_recv_nonblocking(transport->descriptor,
                                                     buffer, capacity, out_read);
#if FLAT_WITH_TLS
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TLS) {
        if (flat_tls_stream_read(transport->tls, buffer, capacity, out_read) != 0)
            return -1;
        return *out_read ? 1 : 0;
    }
#endif
    return -1;
}

int flat_ws_peer_transport_write(FlatWsPeerTransport *transport,
                                 const unsigned char *data, size_t length,
                                 size_t *out_written) {
    if (out_written) *out_written = 0;
    if (!transport || (!data && length) || !out_written) return -1;
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TCP)
        return flat_ws_server_peer_send_bytes_nonblocking(transport->descriptor,
                                                           data, length, out_written);
#if FLAT_WITH_TLS
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TLS) {
        FlatTlsResult result = flat_tls_stream_write(transport->tls, data, length,
                                                     out_written);
        if (result == FLAT_TLS_ERROR) return -1;
        if (result == FLAT_TLS_WANT_IO && !*out_written) return 1;
        return 0;
    }
#endif
    return -1;
}

int flat_ws_peer_transport_tls_feed(FlatWsPeerTransport *transport,
                                    const void *ciphertext, size_t length) {
#if FLAT_WITH_TLS
    return transport && transport->kind == FLAT_WS_PEER_TRANSPORT_TLS
        ? flat_tls_stream_feed(transport->tls, ciphertext, length) : -1;
#else
    (void)transport; (void)ciphertext; (void)length; return -1;
#endif
}

FlatTlsResult flat_ws_peer_transport_tls_pump(FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    return transport && transport->kind == FLAT_WS_PEER_TRANSPORT_TLS
        ? flat_tls_stream_pump(transport->tls) : FLAT_TLS_ERROR;
#else
    (void)transport; return FLAT_TLS_ERROR;
#endif
}

int flat_ws_peer_transport_tls_drain(FlatWsPeerTransport *transport,
                                     void *buffer, size_t capacity,
                                     size_t *out_written) {
#if FLAT_WITH_TLS
    return transport && transport->kind == FLAT_WS_PEER_TRANSPORT_TLS
        ? flat_tls_stream_drain(transport->tls, buffer, capacity, out_written) : -1;
#else
    (void)transport; (void)buffer; (void)capacity; (void)out_written; return -1;
#endif
}

size_t flat_ws_peer_transport_tls_pending_ciphertext(const FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return 0;
#if FLAT_WITH_TLS
    return flat_tls_stream_pending_ciphertext(transport->tls) +
        (transport->handshake_output_length - transport->handshake_output_offset);
#else
    return 0;
#endif
#else
    (void)transport; return 0;
#endif
}

FlatTlsState flat_ws_peer_transport_tls_state(const FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    return transport && transport->kind == FLAT_WS_PEER_TRANSPORT_TLS
        ? flat_tls_stream_state(transport->tls) : FLAT_TLS_STATE_FAILED;
#else
    (void)transport; return FLAT_TLS_STATE_FAILED;
#endif
}


int flat_ws_peer_transport_tls_handshake_io(FlatWsPeerTransport *transport,
                                            unsigned readiness,
                                            unsigned *out_events) {
#if !FLAT_WITH_TLS
    (void)transport; (void)readiness;
    if (out_events) *out_events = 0;
    return -1;
#else
    unsigned char input[16384];
    size_t received = 0, written = 0;
    int rc;
    FlatTlsResult pump_result;
    FlatTlsState state;
    unsigned wanted = FLAT_IO_EVENT_READ;
    if (out_events) *out_events = 0;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS ||
        !transport->tls || !out_events) return -1;

    /* Retry a previously backpressured ciphertext chunk before reading more. */
    if (transport->handshake_input_length) {
        rc = flat_tls_stream_feed(transport->tls, transport->handshake_input,
                                  transport->handshake_input_length);
        if (rc < 0) return -1;
        if (rc == 0) transport->handshake_input_length = 0;
    }

    if ((readiness & FLAT_IO_EVENT_READ) &&
        transport->handshake_input_length == 0) {
        rc = flat_ws_server_peer_recv_nonblocking(transport->descriptor,
                input, sizeof input, &received);
        if (rc < 0) return -1;
        if (rc > 0) {
            rc = flat_tls_stream_feed(transport->tls, input, received);
            if (rc < 0) return -1;
            if (rc > 0) {
                memcpy(transport->handshake_input, input, received);
                transport->handshake_input_length = received;
            }
        }
    }

    pump_result = flat_tls_stream_pump(transport->tls);
    if (pump_result == FLAT_TLS_ERROR) return -1;

    if (transport->handshake_output_offset == transport->handshake_output_length) {
        transport->handshake_output_offset = 0;
        transport->handshake_output_length = 0;
        if (flat_tls_stream_pending_ciphertext(transport->tls)) {
            if (flat_tls_stream_drain(transport->tls, transport->handshake_output,
                    sizeof transport->handshake_output,
                    &transport->handshake_output_length) != 0) return -1;
        }
    }
    if (transport->handshake_output_offset < transport->handshake_output_length &&
        (readiness & FLAT_IO_EVENT_WRITE)) {
        rc = flat_ws_server_peer_send_bytes_nonblocking(transport->descriptor,
                transport->handshake_output + transport->handshake_output_offset,
                transport->handshake_output_length - transport->handshake_output_offset,
                &written);
        if (rc < 0) return -1;
        transport->handshake_output_offset += written;
        if (transport->handshake_output_offset == transport->handshake_output_length) {
            transport->handshake_output_offset = 0;
            transport->handshake_output_length = 0;
        }
    }

    state = flat_tls_stream_state(transport->tls);
    if (state == FLAT_TLS_STATE_FAILED || state == FLAT_TLS_STATE_CLOSED) return -1;
    if (transport->handshake_output_length ||
        flat_tls_stream_pending_ciphertext(transport->tls)) wanted |= FLAT_IO_EVENT_WRITE;
    *out_events = wanted;
    return state == FLAT_TLS_STATE_OPEN ? 1 : 0;
#endif
}
