#ifndef FLAT_RUNTIME_VIRTUAL_TCP_H
#define FLAT_RUNTIME_VIRTUAL_TCP_H

#include "flat_runtime.h"
#include "flat_virtual_net.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatRuntimeVirtualTcp FlatRuntimeVirtualTcp;

/* Runtime adapter for in-memory TCP. The FlatVirtualNet is externally owned
 * and may be shared by multiple runtimes. All operations run on its serialized
 * event loop, just like the virtual UDP adapter. */
int flat_runtime_virtual_tcp_attach(FlatRuntime *runtime, FlatVirtualNet *network);
FlatRuntimeVirtualTcp *flat_runtime_virtual_tcp_get(FlatRuntime *runtime);
FlatRuntimeVirtualTcp *flat_runtime_virtual_tcp_create(FlatRuntime *runtime,
                                                       FlatVirtualNet *network);
int flat_runtime_virtual_tcp_destroy(FlatRuntimeVirtualTcp *tcp);
int flat_runtime_virtual_tcp_connect(FlatRuntimeVirtualTcp *tcp, const char *host,
                                     uint16_t port, uint32_t timeout_ms,
                                     uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_virtual_tcp_peer_source(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id,
                                         uint64_t *out_source_id);
int flat_runtime_virtual_tcp_listen(FlatRuntimeVirtualTcp *tcp, const char *host,
                                    uint16_t port, int backlog,
                                    uint64_t *out_listener_id,
                                    uint64_t *out_source_id, uint16_t *out_bound_port);
int flat_runtime_virtual_tcp_listener_source(FlatRuntimeVirtualTcp *tcp,
                                              uint64_t listener_id,
                                              uint64_t *out_source_id);
int flat_runtime_virtual_tcp_listener_port(FlatRuntimeVirtualTcp *tcp,
                                            uint64_t listener_id,
                                            uint16_t *out_bound_port);
int flat_runtime_virtual_tcp_stop(FlatRuntimeVirtualTcp *tcp, uint64_t listener_id);
int flat_runtime_virtual_tcp_send(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id,
                                  const void *data, size_t length);
int flat_runtime_virtual_tcp_shutdown_write(FlatRuntimeVirtualTcp *tcp,
                                            uint64_t socket_id);
int flat_runtime_virtual_tcp_close(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id);
int flat_runtime_virtual_tcp_peer_state(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id);
int flat_runtime_virtual_tcp_listener_state(FlatRuntimeVirtualTcp *tcp,
                                            uint64_t listener_id);
void flat_runtime_virtual_tcp_event_consumed(FlatRuntimeVirtualTcp *tcp,
                                              uint64_t source_id);

#ifdef __cplusplus
}
#endif
#endif
