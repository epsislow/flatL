#include "flat_ws_peer_transport.h"
#include "flat_ws_server_transport.h"
#include "flat_ws_server_frames_internal.h"
#include "flat_io_reactor.h"
#include "flat_sync.h"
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
    int tls_shutdown_started;
    FlatMutex mutex;
    int mutex_ready;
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
    if (flat_mutex_init(&transport->mutex) != 0) { free(transport); return NULL; }
    transport->mutex_ready = 1;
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
    if (transport->mutex_ready) flat_mutex_destroy(&transport->mutex);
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
    int rc = -1;
    if (out_read) *out_read = 0;
    if (!transport || !buffer || !capacity || !out_read) return -1;
    flat_mutex_lock(&transport->mutex);
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TCP)
        rc = flat_ws_server_peer_recv_nonblocking(transport->descriptor,
                                                  buffer, capacity, out_read);
#if FLAT_WITH_TLS
    else if (transport->kind == FLAT_WS_PEER_TRANSPORT_TLS) {
        if (flat_tls_stream_read(transport->tls, buffer, capacity, out_read) == 0)
            rc = *out_read ? 1 : 0;
    }
#endif
    flat_mutex_unlock(&transport->mutex);
    return rc;
}

int flat_ws_peer_transport_write(FlatWsPeerTransport *transport,
                                 const unsigned char *data, size_t length,
                                 size_t *out_written) {
    int rc = -1;
    if (out_written) *out_written = 0;
    if (!transport || (!data && length) || !out_written) return -1;
    flat_mutex_lock(&transport->mutex);
    if (transport->kind == FLAT_WS_PEER_TRANSPORT_TCP)
        rc = flat_ws_server_peer_send_bytes_nonblocking(transport->descriptor,
                                                        data, length, out_written);
#if FLAT_WITH_TLS
    else if (transport->kind == FLAT_WS_PEER_TRANSPORT_TLS) {
        FlatTlsResult result = flat_tls_stream_write(transport->tls, data, length,
                                                     out_written);
        if (result == FLAT_TLS_ERROR) rc = -1;
        else if (result == FLAT_TLS_WANT_IO && !*out_written) rc = 1;
        else rc = 0;
    }
#endif
    flat_mutex_unlock(&transport->mutex);
    return rc;
}

int flat_ws_peer_transport_tls_feed(FlatWsPeerTransport *transport,
                                    const void *ciphertext, size_t length) {
#if FLAT_WITH_TLS
    int rc;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return -1;
    flat_mutex_lock(&transport->mutex);
    rc = flat_tls_stream_feed(transport->tls, ciphertext, length);
    flat_mutex_unlock(&transport->mutex);
    return rc;
#else
    (void)transport; (void)ciphertext; (void)length; return -1;
#endif
}

FlatTlsResult flat_ws_peer_transport_tls_pump(FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    FlatTlsResult rc;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return FLAT_TLS_ERROR;
    flat_mutex_lock(&transport->mutex);
    rc = flat_tls_stream_pump(transport->tls);
    flat_mutex_unlock(&transport->mutex);
    return rc;
#else
    (void)transport; return FLAT_TLS_ERROR;
#endif
}

int flat_ws_peer_transport_tls_drain(FlatWsPeerTransport *transport,
                                     void *buffer, size_t capacity,
                                     size_t *out_written) {
#if FLAT_WITH_TLS
    int rc;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return -1;
    flat_mutex_lock(&transport->mutex);
    rc = flat_tls_stream_drain(transport->tls, buffer, capacity, out_written);
    flat_mutex_unlock(&transport->mutex);
    return rc;
#else
    (void)transport; (void)buffer; (void)capacity; (void)out_written; return -1;
#endif
}

size_t flat_ws_peer_transport_tls_pending_ciphertext(const FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    size_t pending;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return 0;
    flat_mutex_lock((FlatMutex *)&transport->mutex);
    pending = flat_tls_stream_pending_ciphertext(transport->tls) +
        (transport->handshake_output_length - transport->handshake_output_offset);
    flat_mutex_unlock((FlatMutex *)&transport->mutex);
    return pending;
#else
    (void)transport; return 0;
#endif
}

FlatTlsState flat_ws_peer_transport_tls_state(const FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    FlatTlsState state;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return FLAT_TLS_STATE_FAILED;
    flat_mutex_lock((FlatMutex *)&transport->mutex);
    state = flat_tls_stream_state(transport->tls);
    flat_mutex_unlock((FlatMutex *)&transport->mutex);
    return state;
#else
    (void)transport; return FLAT_TLS_STATE_FAILED;
#endif
}

int flat_ws_peer_transport_tls_shutdown_begin(FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    FlatTlsResult result;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS || !transport->tls)
        return -1;
    flat_mutex_lock(&transport->mutex);
    if (transport->tls_shutdown_started) {
        flat_mutex_unlock(&transport->mutex);
        return 0;
    }
    result = flat_tls_stream_shutdown(transport->tls);
    if (result == FLAT_TLS_ERROR) {
        flat_mutex_unlock(&transport->mutex);
        return -1;
    }
    transport->tls_shutdown_started = 1;
    flat_mutex_unlock(&transport->mutex);
    return 0;
#else
    (void)transport; return -1;
#endif
}

int flat_ws_peer_transport_tls_shutdown_started(const FlatWsPeerTransport *transport) {
#if FLAT_WITH_TLS
    int started;
    if (!transport || transport->kind != FLAT_WS_PEER_TRANSPORT_TLS) return 0;
    flat_mutex_lock((FlatMutex *)&transport->mutex);
    started = transport->tls_shutdown_started;
    flat_mutex_unlock((FlatMutex *)&transport->mutex);
    return started;
#else
    (void)transport; return 0;
#endif
}


int flat_ws_peer_transport_tls_io_step(FlatWsPeerTransport *transport,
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
    flat_mutex_lock(&transport->mutex);

    /* Retry a previously backpressured ciphertext chunk before reading more. */
    if (transport->handshake_input_length) {
        rc = flat_tls_stream_feed(transport->tls, transport->handshake_input,
                                  transport->handshake_input_length);
        if (rc < 0) { flat_mutex_unlock(&transport->mutex); return -1; }
        if (rc == 0) transport->handshake_input_length = 0;
    }

    if ((readiness & FLAT_IO_EVENT_READ) &&
        transport->handshake_input_length == 0) {
        rc = flat_ws_server_peer_recv_nonblocking(transport->descriptor,
                input, sizeof input, &received);
        if (rc < 0) { flat_mutex_unlock(&transport->mutex); return -1; }
        if (rc > 0) {
            rc = flat_tls_stream_feed(transport->tls, input, received);
            if (rc < 0) { flat_mutex_unlock(&transport->mutex); return -1; }
            if (rc > 0) {
                memcpy(transport->handshake_input, input, received);
                transport->handshake_input_length = received;
            }
        }
    }

    pump_result = flat_tls_stream_pump(transport->tls);
    if (pump_result == FLAT_TLS_ERROR) { flat_mutex_unlock(&transport->mutex); return -1; }

    /* A prior feed may have hit the bounded TLS input queue. Pumping can free
     * capacity even when the socket has no new READ edge; retry the retained
     * chunk immediately so it cannot become stranded waiting for new traffic. */
    if (transport->handshake_input_length) {
        rc = flat_tls_stream_feed(transport->tls, transport->handshake_input,
                                  transport->handshake_input_length);
        if (rc < 0) { flat_mutex_unlock(&transport->mutex); return -1; }
        if (rc == 0) {
            transport->handshake_input_length = 0;
            pump_result = flat_tls_stream_pump(transport->tls);
            if (pump_result == FLAT_TLS_ERROR) { flat_mutex_unlock(&transport->mutex); return -1; }
        }
    }

    if (transport->handshake_output_offset == transport->handshake_output_length) {
        transport->handshake_output_offset = 0;
        transport->handshake_output_length = 0;
        if (flat_tls_stream_pending_ciphertext(transport->tls)) {
            if (flat_tls_stream_drain(transport->tls, transport->handshake_output,
                    sizeof transport->handshake_output,
                    &transport->handshake_output_length) != 0) { flat_mutex_unlock(&transport->mutex); return -1; }
        }
    }
    if (transport->handshake_output_offset < transport->handshake_output_length &&
        (readiness & FLAT_IO_EVENT_WRITE)) {
        rc = flat_ws_server_peer_send_bytes_nonblocking(transport->descriptor,
                transport->handshake_output + transport->handshake_output_offset,
                transport->handshake_output_length - transport->handshake_output_offset,
                &written);
        if (rc < 0) { flat_mutex_unlock(&transport->mutex); return -1; }
        transport->handshake_output_offset += written;
        if (transport->handshake_output_offset == transport->handshake_output_length) {
            transport->handshake_output_offset = 0;
            transport->handshake_output_length = 0;
        }
    }

    state = flat_tls_stream_state(transport->tls);
    if (state == FLAT_TLS_STATE_FAILED) { flat_mutex_unlock(&transport->mutex); return -1; }
    if (state == FLAT_TLS_STATE_CLOSED) {
        *out_events = 0;
        flat_mutex_unlock(&transport->mutex);
        return 1;
    }
    if (transport->handshake_output_length ||
        flat_tls_stream_pending_ciphertext(transport->tls)) wanted |= FLAT_IO_EVENT_WRITE;
    *out_events = wanted;
    flat_mutex_unlock(&transport->mutex);
    return state == FLAT_TLS_STATE_OPEN ? 1 : 0;
#endif
}

int flat_ws_peer_transport_tls_handshake_io(FlatWsPeerTransport *transport,
                                            unsigned readiness,
                                            unsigned *out_events) {
    return flat_ws_peer_transport_tls_io_step(transport, readiness, out_events);
}
