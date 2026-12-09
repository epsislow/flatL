#ifndef FLAT_WS_SERVER_REGISTRY_H
#define FLAT_WS_SERVER_REGISTRY_H
#include "flat_ws_server_transport.h"
#include "flat_tls.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct FlatWsServerRegistry FlatWsServerRegistry;
/* Registry owns every listener/peer inserted into it. IDs are monotonic and
 * never reused during the registry lifetime. All operations are thread-safe.
 * Closing an entry rejects new operations, interrupts blocking I/O, waits for
 * in-flight operations, then releases the underlying descriptor. Concurrent
 * receives are serialized independently per peer; explicit sends and automatic
 * PONG/CLOSE replies share the peer send lock. */
FlatWsServerRegistry *flat_ws_server_registry_create(void);
int flat_ws_server_registry_listen(FlatWsServerRegistry *, const char *, uint16_t,
                                   int, uint64_t *, uint16_t *, char *, unsigned long);
/* TLS listener owns a cloned immutable server context. Each accepted peer gets
 * an independent server-role FlatTlsStream before HTTP Upgrade begins. */
int flat_ws_server_registry_listen_tls(FlatWsServerRegistry *, const char *, uint16_t,
                                   int, const FlatTlsContext *, uint64_t *, uint16_t *,
                                   char *, unsigned long);
/* Returns a borrowed descriptor for reactor registration. Caller serializes
 * this operation against close_listener; registry retains descriptor ownership. */
int flat_ws_server_registry_listener_descriptor(FlatWsServerRegistry *, uint64_t,
                                                intptr_t *out_descriptor);
int flat_ws_server_registry_accept(FlatWsServerRegistry *, uint64_t, long,
                                   uint64_t *, char *, unsigned long);
int flat_ws_server_registry_upgrade(FlatWsServerRegistry *, uint64_t, long,
                                    char *, unsigned long);
/* Runtime reactor integration for an accepted peer. begin() switches the
 * socket to nonblocking mode and returns its borrowed descriptor. step()
 * advances one readiness-driven handshake step: 0=pending, 1=complete,
 * -1=failed; out_events is the next READ/WRITE interest mask. */
int flat_ws_server_registry_peer_descriptor(FlatWsServerRegistry *, uint64_t,
                                            intptr_t *out_descriptor);
int flat_ws_server_registry_peer_listener(FlatWsServerRegistry *, uint64_t,
                                          uint64_t *out_listener_id);
int flat_ws_server_registry_upgrade_begin(FlatWsServerRegistry *, uint64_t,
                                          intptr_t *out_descriptor,
                                          unsigned *out_events,
                                          char *, unsigned long);
int flat_ws_server_registry_upgrade_step(FlatWsServerRegistry *, uint64_t,
                                         unsigned *out_events,
                                         char *, unsigned long);
/* Readiness-aware variant used by the runtime reactor. It advances a TLS
 * handshake first for TLS listeners, then starts and advances HTTP Upgrade. */
int flat_ws_server_registry_upgrade_step_io(FlatWsServerRegistry *, uint64_t,
                                         unsigned readiness, unsigned *out_events,
                                         char *, unsigned long);
/* Drive established peer transport I/O after HTTP Upgrade. For TLS peers this
 * consumes ciphertext, pumps TLS plaintext and flushes generated ciphertext;
 * out_events is the next READ/WRITE interest mask. TCP peers only require READ. */
int flat_ws_server_registry_peer_transport_step_io(FlatWsServerRegistry *, uint64_t,
                                         unsigned readiness, unsigned *out_events,
                                         char *, unsigned long);
int flat_ws_server_registry_frame_start(FlatWsServerRegistry *, uint64_t);
/* -2=not yet armed, 0=would block, 1=event, -1=closed/protocol/I/O error. */
int flat_ws_server_registry_frame_read(FlatWsServerRegistry *, uint64_t,
                                       FlatWsServerFrameEvent *, char *, unsigned long);
/* Synchronous legacy send/receive are TCP-only. TLS peers must use the
 * bounded queued-send and event-driven frame-read APIs so ciphertext is always
 * processed by the socket reactor. */
int flat_ws_server_registry_send(FlatWsServerRegistry *, uint64_t, FlatWsServerOpcode,
                                 const void *, unsigned long, char *, unsigned long);
/* Queue one encoded server frame without blocking. Returns 0=queued, 1=backpressure, -1=error.
 * Each peer is limited to 4 MiB / 256 frames; the registry-wide aggregate is
 * limited to 16 MiB / 1024 frames, including frames currently being enqueued. */
int flat_ws_server_registry_send_enqueue(FlatWsServerRegistry *, uint64_t, FlatWsServerOpcode,
                                         const void *, unsigned long, char *, unsigned long);
/* Queue a CLOSE frame and reject subsequent sends. The peer is closed by the
 * runtime only after the queued frame and all earlier frames have flushed. */
int flat_ws_server_registry_send_close_enqueue(FlatWsServerRegistry *, uint64_t,
                                               const void *, unsigned long,
                                               char *, unsigned long);
/* Flush at most one bounded write quantum. Returns 0=drained, 1=still pending,
 * -1=I/O error. out_close_after_flush is set once a close-marked queue drains. */
int flat_ws_server_registry_send_flush(FlatWsServerRegistry *, uint64_t, int *, int *,
                                       char *, unsigned long);
int flat_ws_server_registry_receive(FlatWsServerRegistry *, uint64_t, long, unsigned long,
                                    FlatWsServerMessage *, char *, unsigned long);
int flat_ws_server_registry_close_peer(FlatWsServerRegistry *, uint64_t);
int flat_ws_server_registry_close_listener(FlatWsServerRegistry *, uint64_t);
/* Introspection states: listener 0=unknown, 1=listening, 2=closing, 3=closed;
 * peer 0=unknown, 1=handshaking, 2=open, 3=closing, 4=closed, 5=failed. */
int flat_ws_server_registry_listener_state(FlatWsServerRegistry *, uint64_t);
int flat_ws_server_registry_peer_state(FlatWsServerRegistry *, uint64_t);
/* Snapshot of non-closed peers belonging to a known listener. Returns -2
 * when capacity is too small and reports the required count. */
int flat_ws_server_registry_listener_peers(FlatWsServerRegistry *, uint64_t,
                                            uint64_t *, size_t, size_t *);
/* Returns -1 if called from an operation using this registry; otherwise waits
 * for all in-flight operations and destroys all remaining resources. */
int flat_ws_server_registry_destroy(FlatWsServerRegistry *);

#ifdef FLAT_RUNTIME_TESTING
/* Test-only one-shot allocation failures: 1=encoded frame, 2=queue node. */
void flat_ws_server_registry_test_fail_next_alloc(int stage);
#endif
#ifdef __cplusplus
}
#endif
#endif
