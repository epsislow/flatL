#ifndef FLAT_RUNTIME_WS_SERVER_H
#define FLAT_RUNTIME_WS_SERVER_H

#include "flat_runtime.h"
#include "flat_ws_server_registry.h"
#include "flat_tls.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Runtime-owned WebSocket server operations. The runtime owns all descriptors.
 * Listener readiness is monitored by one FlatIoService thread. Accepted peer IDs
 * are queued for the host and retrieved with next_peer(); the I/O thread never
 * executes VM code. Accepted IDs are held in a bounded queue (1024 entries).
 * The I/O service incrementally performs the HTTP Upgrade handshake for every
 * accepted TCP peer. Peer IDs are published only after the 101 response has
 * been fully written. The compatibility accept() API waits for that queue;
 * next_peer() is nonblocking. The explicit upgrade() call remains as a
 * compatibility check and succeeds for peers already upgraded by the service.
 * After Upgrade, the same service incrementally decodes incoming WebSocket
 * frames and places complete data/control events in a bounded queue (1024
 * events / 16 MiB of payload). The I/O thread never executes VM code; the host
 * polls next_event(). */
int flat_runtime_ws_server_listen(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  uint64_t *out_listener_id,
                                  uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity);
/* Internal runtime API for a TLS WebSocket listener. The registry clones the
 * immutable server context and creates one TLS stream per accepted peer. */
int flat_runtime_ws_server_listen_tls(FlatRuntime *runtime, const char *host,
                                  uint16_t port, int backlog,
                                  const FlatTlsContext *tls_context,
                                  uint64_t *out_listener_id,
                                  uint16_t *out_bound_port,
                                  char *error, unsigned long error_capacity);
int flat_runtime_ws_server_accept(FlatRuntime *runtime, uint64_t listener_id,
                                  long timeout_ms, uint64_t *out_peer_id,
                                  char *error, unsigned long error_capacity);
/* Retrieve one peer whose HTTP Upgrade handshake has completed. Returns 1
 * when a peer is available, 0 when the queue is empty, and -1 on invalid/unsupported use.
 * The caller receives ownership of the peer ID, not its native descriptor. */
int flat_runtime_ws_server_next_peer(FlatRuntime *runtime,
                                     uint64_t *out_listener_id,
                                     uint64_t *out_peer_id);
/* Extended form that returns the unique runtime socket event source ID in
 * the same dequeue operation. Prefer this when subscribing to peer events. */
int flat_runtime_ws_server_next_peer_ex(FlatRuntime *runtime,
                                        uint64_t *out_listener_id,
                                        uint64_t *out_peer_id,
                                        uint64_t *out_source_id);
/* Resolve the runtime-wide socket event source ID for an upgraded peer.
 * This ID is unique across WebSocket client and server adapters and can be
 * passed to task.spawnFor(..., sourceKind='socket', ...). It remains available
 * until the peer's queued CLOSE event has been published by the scheduler. */
int flat_runtime_ws_server_peer_source_id(FlatRuntime *runtime, uint64_t peer_id,
                                          uint64_t *out_source_id);
/* Resolve the stable socket event source associated with a listener. Subscribe
 * to its "connection" event to receive {listenerId, peerId, sourceId}. */
int flat_runtime_ws_server_listener_source_id(FlatRuntime *runtime, uint64_t listener_id,
                                              uint64_t *out_source_id);
int flat_runtime_ws_server_next_event(FlatRuntime *runtime,
                                      uint64_t *out_peer_id,
                                      FlatWsServerFrameEvent *out_event);
int flat_runtime_ws_server_upgrade(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, char *error,
                                   unsigned long error_capacity);
/* Synchronous compatibility send. Prefer send_queued() for reactor-driven
 * nonblocking delivery from runtime/event-driven applications. */
int flat_runtime_ws_server_send(FlatRuntime *runtime, uint64_t peer_id,
                                FlatWsServerOpcode opcode, const void *data,
                                unsigned long length, char *error,
                                unsigned long error_capacity);
/* Enqueue a server frame for reactor-driven nonblocking delivery. Returns
 * 0=accepted, 1=bounded queue full (backpressure), -1=invalid/closed/error.
 * Each peer is limited to 4 MiB / 256 frames and the runtime aggregate to
 * 16 MiB / 1024 frames. The payload is copied before return; delivery completes
 * asynchronously.
 * Queueing opcode CLOSE rejects later sends and closes the peer after all
 * queued frames, including CLOSE, have flushed. */
int flat_runtime_ws_server_send_queued(FlatRuntime *runtime, uint64_t peer_id,
                                       FlatWsServerOpcode opcode, const void *data,
                                       unsigned long length, char *error,
                                       unsigned long error_capacity);
int flat_runtime_ws_server_receive(FlatRuntime *runtime, uint64_t peer_id,
                                   long timeout_ms, unsigned long max_message_bytes,
                                   FlatWsServerMessage *out_message, char *error,
                                   unsigned long error_capacity);
/* Queue a CLOSE frame and close the peer after all queued output has flushed.
 * Returns 0=queued, 1=backpressure, -1=invalid/closed/error. */
int flat_runtime_ws_server_close_peer_queued(FlatRuntime *runtime, uint64_t peer_id,
                                              char *error, unsigned long error_capacity);
int flat_runtime_ws_server_close_peer(FlatRuntime *runtime, uint64_t peer_id);
int flat_runtime_ws_server_close_listener(FlatRuntime *runtime, uint64_t listener_id);
/* Stop accepting on a listener, then queue graceful CLOSE for every live peer.
 * Returns 0=all CLOSE frames queued, 1=partial backpressure (safe to retry), -1=error.
 * Peers still handshaking/failed are closed at the transport level. */
int flat_runtime_ws_server_close_all(FlatRuntime *runtime, uint64_t listener_id);
/* State values are documented by flat_ws_server_registry.h. */
int flat_runtime_ws_server_listener_state(FlatRuntime *runtime, uint64_t listener_id);
int flat_runtime_ws_server_peer_state(FlatRuntime *runtime, uint64_t peer_id);
/* Allocates a snapshot of live peer IDs for a known listener; caller frees *out_ids. */
int flat_runtime_ws_server_listener_peers(FlatRuntime *runtime, uint64_t listener_id,
                                          uint64_t **out_ids, size_t *out_count);

#ifdef __cplusplus
}
#endif
#endif
