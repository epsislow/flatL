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

/* Optional event-loop-owned external TCP transport. route() returns 1 for the
 * external transport, 0 for the local virtual network, and -1 to reject.
 * open() starts an asynchronous connect; completion is reported with the
 * remote_* methods below. send() returns 0=queued, 1=backpressure, -1=fatal. */
typedef struct FlatRuntimeVirtualTcpRemoteOps {
    int (*route)(void *context, const char *host, uint16_t port);
    int (*open)(void *context, uint64_t socket_id, const char *host,
                uint16_t port, uint32_t timeout_ms);
    int (*send)(void *context, uint64_t socket_id,
                const void *data, size_t length);
    int (*shutdown_write)(void *context, uint64_t socket_id);
    int (*close)(void *context, uint64_t socket_id);
    /* Called after a previously backpressured receive event is consumed. */
    void (*resume)(void *context, uint64_t socket_id);
    /* Called after every remote receive event is consumed; use for stream
     * flow-control credit. This is separate from backpressure retry. */
    void (*event_consumed)(void *context, uint64_t socket_id);
} FlatRuntimeVirtualTcpRemoteOps;

/* Runtime adapter for in-memory TCP. The FlatVirtualNet is externally owned
 * and may be shared by multiple runtimes. All operations run on its serialized
 * event loop, just like the virtual UDP adapter. */
int flat_runtime_virtual_tcp_attach(FlatRuntime *runtime, FlatVirtualNet *network);
int flat_runtime_virtual_tcp_set_remote_ops(FlatRuntimeVirtualTcp *tcp,
        const FlatRuntimeVirtualTcpRemoteOps *ops, void *context);
/* Complete an asynchronous external connect and deliver its stream events.
 * remote_receive() returns -2 when the FlatL event queue applies backpressure;
 * the caller must retain and retry that frame. */
int flat_runtime_virtual_tcp_remote_open(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id);
int flat_runtime_virtual_tcp_remote_receive(FlatRuntimeVirtualTcp *tcp,
        uint64_t socket_id, const void *data, size_t length, int eof);
int flat_runtime_virtual_tcp_remote_close(FlatRuntimeVirtualTcp *tcp, uint64_t socket_id);
int flat_runtime_virtual_tcp_remote_fail(FlatRuntimeVirtualTcp *tcp,
        uint64_t socket_id, const char *operation, const char *category,
        const char *message);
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
