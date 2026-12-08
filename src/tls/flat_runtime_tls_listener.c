#include "flat_runtime_tls.h"
#include "flat_io_reactor.h"
#include <string.h>
static void *flat_runtime_tls_clone_policy(const void *policy) {
    return flat_tls_context_clone((const FlatTlsContext *)policy);
}
static void flat_runtime_tls_release_policy(void *policy) {
    flat_tls_context_destroy((FlatTlsContext *)policy);
}

static void flat_runtime_tls_release_client_stream(void *stream) {
    flat_tls_stream_destroy((FlatTlsStream *)stream);
}

int flat_runtime_tls_connect(FlatRuntime *runtime, const char *host, uint16_t port,
                            uint32_t timeout_ms, const FlatTlsContext *context,
                            const char *peer_hostname, uint64_t *out_socket_id,
                            uint64_t *out_source_id) {
    FlatTlsStream *stream;
    int rc;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    if (!runtime || !host || !*host || !context || !peer_hostname ||
        !*peer_hostname || !out_socket_id || !out_source_id) return -1;
    stream = flat_tls_client_stream_create((FlatTlsContext *)context,
            peer_hostname, 32768u, 32768u);
    if (!stream) return -1;
    rc = flat_runtime_tcp_connect_with_attachment(runtime, host, port, timeout_ms,
            stream, flat_runtime_tls_release_client_stream,
            out_socket_id, out_source_id);
    if (rc != 0) flat_tls_stream_destroy(stream);
    return rc;
}
#ifdef FLAT_RUNTIME_TESTING
int flat_runtime_tls_test_connect_fallback(FlatRuntime *runtime,
                            uint16_t first_port, uint16_t second_port,
                            uint32_t timeout_ms, FlatTlsStream *stream,
                            uint64_t *out_socket_id, uint64_t *out_source_id) {
    if (!stream) return -1;
    return flat_runtime_tcp_test_connect_fallback_attachment(runtime,
            first_port, second_port, timeout_ms, stream,
            flat_runtime_tls_release_client_stream, out_socket_id, out_source_id);
}
int flat_runtime_tls_test_connect_fallback_addresses(FlatRuntime *runtime,
                            const char *first_host, uint16_t first_port,
                            const char *second_host, uint16_t second_port,
                            uint32_t timeout_ms, FlatTlsStream *stream,
                            uint64_t *out_socket_id, uint64_t *out_source_id) {
    if (!stream) return -1;
    return flat_runtime_tcp_test_connect_fallback_addresses(runtime, first_host, first_port,
            second_host, second_port, timeout_ms, stream,
            flat_runtime_tls_release_client_stream, out_socket_id, out_source_id);
}
#endif

int flat_runtime_tls_listen(FlatRuntime *runtime, const char *host,
                            uint16_t port, int backlog,
                            const FlatTlsContext *context,
                            uint64_t *out_listener_id,
                            uint64_t *out_source_id,
                            uint16_t *out_bound_port) {
    FlatTlsContext *owned;
    int rc;
    if (!runtime || !host || !context || !out_listener_id || !out_source_id || !out_bound_port) return -1;
    owned = flat_tls_context_clone(context);
    if (!owned) return -1;
    rc = flat_runtime_tcp_listen_with_policy(runtime, host, port, backlog, owned, flat_runtime_tls_clone_policy,
            flat_runtime_tls_release_policy, out_listener_id, out_source_id, out_bound_port);
    if (rc != 0) flat_tls_context_destroy(owned);
    return rc;
}

FlatTlsStream *flat_runtime_tls_peer_stream_create(FlatRuntime *runtime,
                            uint64_t socket_id,
                            size_t plaintext_limit,
                            size_t ciphertext_limit) {
    void *policy = NULL;
    void (*release_policy)(void *) = NULL;
    FlatTlsStream *stream = NULL;
    int rc;
    if (!runtime || !socket_id) return NULL;
    rc = flat_runtime_tcp_peer_policy_clone(runtime, socket_id,
                                             &policy, &release_policy);
    if (rc != 0) return NULL;
    stream = flat_tls_stream_create((FlatTlsContext *)policy, FLAT_TLS_SERVER,
                                    NULL, plaintext_limit, ciphertext_limit);
    if (release_policy) release_policy(policy);
    return stream;
}

static void flat_runtime_tls_release_stream(void *stream) {
    flat_tls_stream_destroy((FlatTlsStream *)stream);
}

static int flat_runtime_tls_stream_exists(void *attachment, void *context) {
    (void)attachment;
    (void)context;
    return 0;
}

int flat_runtime_tls_peer_stream_ensure(FlatRuntime *runtime, uint64_t socket_id,
                            size_t plaintext_limit, size_t ciphertext_limit) {
    FlatTlsStream *stream;
    int rc;
    if (!runtime || !socket_id) return -1;
    rc = flat_runtime_tcp_peer_attachment_access(runtime, socket_id,
                                                  flat_runtime_tls_stream_exists, NULL);
    if (rc == 0) return 0;
    if (rc < 0) return -1;
    stream = flat_runtime_tls_peer_stream_create(runtime, socket_id,
                                                  plaintext_limit, ciphertext_limit);
    if (!stream) return -1;
    rc = flat_runtime_tcp_peer_attachment_set(runtime, socket_id, stream,
                                               flat_runtime_tls_release_stream);
    if (rc == 0) return 0; /* ownership transferred to peer */
    flat_tls_stream_destroy(stream);
    if (rc == 1) {
        rc = flat_runtime_tcp_peer_attachment_access(runtime, socket_id,
                                                      flat_runtime_tls_stream_exists, NULL);
        return rc == 0 ? 0 : -1;
    }
    return -1;
}

typedef struct FlatRuntimeTlsPeerAccessContext {
    FlatRuntimeTlsPeerStreamFn callback;
    void *context;
} FlatRuntimeTlsPeerAccessContext;

static int flat_runtime_tls_peer_access_adapter(void *attachment, void *opaque) {
    FlatRuntimeTlsPeerAccessContext *access =
        (FlatRuntimeTlsPeerAccessContext *)opaque;
    return access->callback((FlatTlsStream *)attachment, access->context);
}

int flat_runtime_tls_peer_stream_access(FlatRuntime *runtime, uint64_t socket_id,
                            FlatRuntimeTlsPeerStreamFn callback, void *context) {
    FlatRuntimeTlsPeerAccessContext access;
    if (!callback) return -1;
    access.callback = callback;
    access.context = context;
    return flat_runtime_tcp_peer_attachment_access(runtime, socket_id,
             flat_runtime_tls_peer_access_adapter, &access);
}

typedef struct FlatRuntimeTlsStepContext {
    const void *input;
    size_t input_length;
    void *output;
    size_t output_capacity;
    size_t output_length;
    FlatTlsResult result;
    FlatTlsState state;
} FlatRuntimeTlsStepContext;

static int flat_runtime_tls_handshake_step_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsStepContext *step = (FlatRuntimeTlsStepContext *)opaque;
    step->result = flat_tls_stream_pump(stream);
    step->state = flat_tls_stream_state(stream);
    return 0;
}

typedef struct FlatRuntimeTlsInterestContext {
    int events;
} FlatRuntimeTlsInterestContext;

static int flat_runtime_tls_handshake_interest_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsInterestContext *interest = (FlatRuntimeTlsInterestContext *)opaque;
    FlatTlsState state = flat_tls_stream_state(stream);
    if (state == FLAT_TLS_STATE_OPEN) {
        interest->events = 0;
    } else if (state == FLAT_TLS_STATE_FAILED || state == FLAT_TLS_STATE_CLOSED) {
        interest->events = -1;
    } else {
        interest->events = flat_tls_stream_pending_ciphertext(stream)
            ? FLAT_IO_EVENT_WRITE : FLAT_IO_EVENT_READ;
    }
    return 0;
}

int flat_runtime_tls_peer_handshake_events(FlatRuntime *runtime, uint64_t socket_id) {
    FlatRuntimeTlsInterestContext interest;
    int rc;
    interest.events = -1;
    rc = flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_handshake_interest_cb, &interest);
    return rc == 0 ? interest.events : -1;
}

FlatTlsResult flat_runtime_tls_peer_handshake_step(FlatRuntime *runtime,
                            uint64_t socket_id) {
    FlatRuntimeTlsStepContext step;
    int rc;
    memset(&step, 0, sizeof step);
    step.result = FLAT_TLS_ERROR;
    rc = flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_handshake_step_cb, &step);
    return rc == 0 ? step.result : FLAT_TLS_ERROR;
}

int flat_runtime_tls_peer_handshake_drive(FlatRuntime *runtime,
                            uint64_t socket_id,
                            size_t plaintext_limit, size_t ciphertext_limit,
                            int *out_events) {
    FlatTlsResult result;
    int events;
    if (out_events) *out_events = 0;
    if (!runtime || !socket_id || !out_events) return -1;
    if (flat_runtime_tls_peer_stream_ensure(runtime, socket_id,
            plaintext_limit, ciphertext_limit) != 0) return -1;
    result = flat_runtime_tls_peer_handshake_step(runtime, socket_id);
    if (result == FLAT_TLS_ERROR) return -1;
    events = flat_runtime_tls_peer_handshake_events(runtime, socket_id);
    if (events < 0) return -1;
    if (result == FLAT_TLS_DONE || events == 0) {
        *out_events = 0;
        return 0;
    }
    if (events != FLAT_IO_EVENT_READ && events != FLAT_IO_EVENT_WRITE) return -1;
    *out_events = events;
    return 1;
}

int flat_runtime_tls_peer_handshake_io(FlatRuntime *runtime,
                            uint64_t socket_id,
                            const void *input, size_t input_length,
                            void *output, size_t output_capacity,
                            size_t *output_length, int *out_events) {
    int feed_rc, drive_rc, events;
    size_t written = 0;
    if (output_length) *output_length = 0;
    if (out_events) *out_events = 0;
    if (!runtime || !socket_id || (!input && input_length) || !output ||
        !output_capacity || !output_length || !out_events) return -1;
    if (flat_runtime_tls_peer_stream_ensure(runtime, socket_id,
            32768u, 32768u) != 0) return -1;
    if (input_length) {
        feed_rc = flat_runtime_tls_peer_cipher_feed(runtime, socket_id,
                                                     input, input_length);
        if (feed_rc < 0) return -1;
        if (feed_rc > 0) {
            *out_events = FLAT_IO_EVENT_READ;
            return 1; /* caller retains and retries the exact input chunk */
        }
    }
    drive_rc = flat_runtime_tls_peer_handshake_drive(runtime, socket_id,
            32768u, 32768u, &events);
    if (drive_rc < 0) return -1;
    if (flat_runtime_tls_peer_cipher_drain(runtime, socket_id, output,
            output_capacity, &written) != 0) return -1;
    *output_length = written;
    if (drive_rc == 0) {
        *out_events = 0;
        return 0;
    }
    /* Draining the generated records may have changed WRITE interest to READ. */
    events = flat_runtime_tls_peer_handshake_events(runtime, socket_id);
    if (events < 0) return -1;
    *out_events = events;
    return 1;
}

static int flat_runtime_tls_cipher_feed_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsStepContext *step = (FlatRuntimeTlsStepContext *)opaque;
    step->result = flat_tls_stream_feed(stream, step->input, step->input_length) == 0
        ? FLAT_TLS_DONE : FLAT_TLS_ERROR;
    return step->result == FLAT_TLS_DONE ? 0 : -1;
}

int flat_runtime_tls_peer_cipher_feed(FlatRuntime *runtime, uint64_t socket_id,
                            const void *data, size_t length) {
    FlatRuntimeTlsStepContext step;
    int rc;
    if (!runtime || !socket_id || (!data && length)) return -1;
    memset(&step, 0, sizeof step);
    step.input = data;
    step.input_length = length;
    rc = flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_cipher_feed_cb, &step);
    return rc == 0 ? 0 : (rc == 1 ? 1 : -1);
}

static int flat_runtime_tls_cipher_drain_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsStepContext *step = (FlatRuntimeTlsStepContext *)opaque;
    return flat_tls_stream_drain(stream, step->output, step->output_capacity,
                                 &step->output_length);
}

int flat_runtime_tls_peer_cipher_drain(FlatRuntime *runtime, uint64_t socket_id,
                            void *buffer, size_t capacity, size_t *written) {
    FlatRuntimeTlsStepContext step;
    int rc;
    if (written) *written = 0;
    if (!runtime || !socket_id || !buffer || !capacity || !written) return -1;
    memset(&step, 0, sizeof step);
    step.output = buffer;
    step.output_capacity = capacity;
    rc = flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_cipher_drain_cb, &step);
    if (rc != 0) return -1;
    *written = step.output_length;
    return 0;
}

static int flat_runtime_tls_state_cb(FlatTlsStream *stream, void *opaque) {
    FlatRuntimeTlsStepContext *step = (FlatRuntimeTlsStepContext *)opaque;
    step->state = flat_tls_stream_state(stream);
    return 0;
}

FlatTlsState flat_runtime_tls_peer_stream_state(FlatRuntime *runtime,
                            uint64_t socket_id) {
    FlatRuntimeTlsStepContext step;
    memset(&step, 0, sizeof step);
    step.state = FLAT_TLS_STATE_FAILED;
    if (flat_runtime_tls_peer_stream_access(runtime, socket_id,
            flat_runtime_tls_state_cb, &step) != 0)
        return FLAT_TLS_STATE_FAILED;
    return step.state;
}
