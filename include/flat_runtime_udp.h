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
int flat_runtime_udp_state(FlatRuntime *runtime, uint64_t socket_id);
void flat_runtime_udp_event_consumed(FlatRuntimeUdp *udp, uint64_t source_id);
FlatRuntimeUdp *flat_runtime_udp_create(FlatRuntime *runtime);
int flat_runtime_udp_destroy(FlatRuntimeUdp *udp);
FlatRuntimeUdp *flat_runtime_udp_get(FlatRuntime *runtime);
#ifdef __cplusplus
}
#endif
#endif
