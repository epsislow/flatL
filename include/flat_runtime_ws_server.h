#ifndef FLAT_RUNTIME_WS_SERVER_H
#define FLAT_RUNTIME_WS_SERVER_H

#include "flat_runtime.h"
#include "flat_ws_server_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Runtime-owned WebSocket server operations. The runtime owns all descriptors.
 * Listener readiness is monitored by one FlatIoService thread. Accepted peer IDs
 * are queued for the host and retrieved with next_peer(); the I/O thread never
 * executes VM code. Accepted IDs are held in a bounded queue (1024 entries).
 * The compatibility accept() API waits for that queue; next_peer() is nonblocking.
 * Upgrade and peer frame I/O remain synchronous at this stage. */
int flat_runtime_ws_server_listen(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  uint64_t *out_listener_id,
                                  uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity);
int flat_runtime_ws_server_accept(FlatRuntime *runtime, uint64_t listener_id,
                                  long timeout_ms, uint64_t *out_peer_id,
                                  char *error, unsigned long error_capacity);
/* Retrieve one peer accepted by the runtime I/O service. Returns 1 when a peer
 * is available, 0 when the queue is empty, and -1 on invalid/unsupported use.
 * The caller receives ownership of the peer ID, not its native descriptor. */
int flat_runtime_ws_server_next_peer(FlatRuntime *runtime,
                                     uint64_t *out_listener_id,
                                     uint64_t *out_peer_id);
int flat_runtime_ws_server_upgrade(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, char *error,
                                   unsigned long error_capacity);
int flat_runtime_ws_server_send(FlatRuntime *runtime, uint64_t peer_id,
                                FlatWsServerOpcode opcode, const void *data,
                                unsigned long length, char *error,
                                unsigned long error_capacity);
int flat_runtime_ws_server_receive(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, unsigned long max_message_bytes,
                                   FlatWsServerMessage *out_message, char *error,
                                   unsigned long error_capacity);
int flat_runtime_ws_server_close_peer(FlatRuntime *runtime, uint64_t peer_id);
int flat_runtime_ws_server_close_listener(FlatRuntime *runtime, uint64_t listener_id);

#ifdef __cplusplus
}
#endif
#endif
