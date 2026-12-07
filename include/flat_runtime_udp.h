#ifndef FLAT_RUNTIME_UDP_H
#define FLAT_RUNTIME_UDP_H
#include "flat_runtime.h"
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct FlatRuntimeUdp FlatRuntimeUdp;
int flat_runtime_udp_bind(FlatRuntime *runtime, const char *host, uint16_t port,
                          uint64_t *out_socket_id, uint64_t *out_source_id,
                          uint16_t *out_bound_port);
int flat_runtime_udp_source(FlatRuntime *runtime, uint64_t socket_id, uint64_t *out_source_id);
int flat_runtime_udp_bound_port(FlatRuntime *runtime, uint64_t socket_id, uint16_t *out_port);
int flat_runtime_udp_send_to(FlatRuntime *runtime, uint64_t socket_id,
                             const char *host, uint16_t port,
                             const void *data, size_t length);
int flat_runtime_udp_close(FlatRuntime *runtime, uint64_t socket_id);
/* Close every active UDP socket during runtime cancellation. */
int flat_runtime_udp_close_all(FlatRuntime *runtime);
int flat_runtime_udp_state(FlatRuntime *runtime, uint64_t socket_id);
void flat_runtime_udp_event_consumed(FlatRuntimeUdp *udp, uint64_t source_id);
#ifdef FLAT_RUNTIME_TESTING
/* Fail the selected subsequent UDP-owned or event-payload allocation (1-based) once. */
void flat_runtime_udp_test_fail_alloc(FlatRuntime *runtime, unsigned allocation_index);
#endif
/* Override the runtime receive buffer capacity for deterministic truncation tests.
 * Zero restores the production capacity. Native tests only. */
void flat_runtime_udp_test_receive_capacity(FlatRuntime *runtime, size_t capacity);
/* Deterministic transport backpressure hook for native runtime tests. */
void flat_runtime_udp_test_force_would_block(FlatRuntime *runtime, int enabled);
/* Inject one deterministic hard send failure for a selected socket (native tests only). */
void flat_runtime_udp_test_fail_next_send(FlatRuntime *runtime, uint64_t socket_id);
/* Inject two numeric resolver candidates for deterministic native fallback tests. */
void flat_runtime_udp_test_resolver_candidates(FlatRuntime *runtime,
                                               const char *first, const char *second);
/* Deterministic resolver scheduling hooks for native runtime tests. */
void flat_runtime_udp_test_resolver_hold(FlatRuntime *runtime, int enabled);
int flat_runtime_udp_test_resolver_wait_active(FlatRuntime *runtime, unsigned wanted, unsigned timeout_ms);
int flat_runtime_udp_test_resolver_queued(FlatRuntime *runtime);
FlatRuntimeUdp *flat_runtime_udp_create(FlatRuntime *runtime);
int flat_runtime_udp_destroy(FlatRuntimeUdp *udp);
FlatRuntimeUdp *flat_runtime_udp_get(FlatRuntime *runtime);
#ifdef __cplusplus
}
#endif
#endif
