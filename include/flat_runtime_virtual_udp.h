#ifndef FLAT_RUNTIME_VIRTUAL_UDP_H
#define FLAT_RUNTIME_VIRTUAL_UDP_H

#include "flat_runtime.h"
#include "flat_virtual_net.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatRuntimeVirtualUdp FlatRuntimeVirtualUdp;

typedef struct FlatRuntimeVirtualUdpRemoteOps {
    int (*route)(void *context, const char *host, uint16_t port);
    /* 0=queued, 1=bounded backpressure, -1=fatal. */
    int (*send_to)(void *context, uint64_t socket_id, const char *host,
                   uint16_t port, const void *data, size_t length);
    int (*close)(void *context, uint64_t socket_id);
    void (*event_consumed)(void *context, uint64_t socket_id);
} FlatRuntimeVirtualUdpRemoteOps;

/* Runtime adapter for the in-memory UDP network. The network is externally
 * owned and may be shared by multiple runtimes. The adapter owns only its
 * endpoint/source registry. All calls must run on the network's serialized
 * event loop. */
/* Attach a virtual network to a runtime. The runtime owns its adapter but not
 * the network; the network must outlive every attached runtime. This API is
 * intended for the WASM backend and deterministic embedded/test hosts. */
int flat_runtime_virtual_udp_attach(FlatRuntime *runtime, FlatVirtualNet *network);
int flat_runtime_virtual_udp_set_remote_ops(FlatRuntimeVirtualUdp *udp,
        const FlatRuntimeVirtualUdpRemoteOps *ops, void *context);
int flat_runtime_virtual_udp_remote_receive(FlatRuntimeVirtualUdp *udp,
        uint64_t socket_id, const void *data, size_t length,
        const char *remote_host, uint16_t remote_port);
FlatRuntimeVirtualUdp *flat_runtime_virtual_udp_get(FlatRuntime *runtime);
FlatRuntimeVirtualUdp *flat_runtime_virtual_udp_create(FlatRuntime *runtime,
                                                        FlatVirtualNet *network);
int flat_runtime_virtual_udp_destroy(FlatRuntimeVirtualUdp *udp);
int flat_runtime_virtual_udp_bind(FlatRuntimeVirtualUdp *udp, const char *host,
                                  uint16_t port, uint64_t *out_socket_id,
                                  uint64_t *out_source_id, uint16_t *out_bound_port);
int flat_runtime_virtual_udp_source(FlatRuntimeVirtualUdp *udp, uint64_t socket_id,
                                    uint64_t *out_source_id);
int flat_runtime_virtual_udp_bound_port(FlatRuntimeVirtualUdp *udp, uint64_t socket_id,
                                        uint16_t *out_bound_port);
int flat_runtime_virtual_udp_send_to(FlatRuntimeVirtualUdp *udp, uint64_t socket_id,
                                     const char *host, uint16_t port,
                                     const void *data, size_t length);
int flat_runtime_virtual_udp_close(FlatRuntimeVirtualUdp *udp, uint64_t socket_id);
int flat_runtime_virtual_udp_state(FlatRuntimeVirtualUdp *udp, uint64_t socket_id);
/* Retry queued delivery after a subscriber frees an event slot. */
void flat_runtime_virtual_udp_event_consumed(FlatRuntimeVirtualUdp *udp,
                                             uint64_t source_id);

#ifdef __cplusplus
}
#endif
#endif
