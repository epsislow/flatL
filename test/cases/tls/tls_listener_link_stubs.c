/*
 * Link-only stub for standalone TLS listener-policy tests.
 *
 * These tests exercise flat_runtime_tls_listen() and accepted-peer helpers,
 * not outbound TLS connect. flat_runtime_tls_listener.c also contains the
 * outbound adapter, whose real implementation belongs to flat_runtime_tcp.c
 * and is intentionally not linked into these focused unit tests.
 */
#include "flat_runtime_tcp.h"

int flat_runtime_tcp_connect_with_attachment(FlatRuntime *runtime,
        const char *host, uint16_t port, uint32_t timeout_ms,
        void *attachment, void (*release_attachment)(void *),
        uint64_t *out_socket_id, uint64_t *out_source_id) {
    (void)runtime;
    (void)host;
    (void)port;
    (void)timeout_ms;
    (void)attachment;
    (void)release_attachment;
    if (out_socket_id) *out_socket_id = 0;
    if (out_source_id) *out_source_id = 0;
    return -1;
}
