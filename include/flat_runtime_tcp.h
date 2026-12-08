#ifndef FLAT_RUNTIME_TCP_H
#define FLAT_RUNTIME_TCP_H

#include "flat_runtime.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatRuntimeTcp FlatRuntimeTcp;

/* Runtime-owned raw TCP listener/peer registry. IDs are runtime-scoped numbers;
 * native descriptors never cross this API. */
int flat_runtime_tcp_connect(FlatRuntime *runtime, const char *host, uint16_t port,
                             uint32_t timeout_ms,
                             uint64_t *out_socket_id, uint64_t *out_source_id);
/* Internal transport-aware connect. The attachment is installed before the
 * socket is registered with the I/O service; ownership transfers on success. */
int flat_runtime_tcp_connect_with_attachment(FlatRuntime *runtime, const char *host,
                             uint16_t port, uint32_t timeout_ms,
                             void *attachment, void (*release_attachment)(void *),
                             uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_tcp_listen(FlatRuntime *runtime, const char *host, uint16_t port,
                            int backlog, uint64_t *out_listener_id,
                            uint64_t *out_source_id, uint16_t *out_bound_port);
/* Variant for listeners that own an immutable transport policy (for example,
 * a cloned FlatTlsContext). Ownership of policy transfers only on success;
 * release_policy is called exactly once when the listener stops or runtime
 * teardown destroys it. clone_policy creates independent per-peer policy
 * ownership at accept time. The policy is installed before I/O registration. */
int flat_runtime_tcp_listen_with_policy(FlatRuntime *runtime, const char *host,
                            uint16_t port, int backlog, void *policy,
                            void *(*clone_policy)(const void *),
                            void (*release_policy)(void *),
                            uint64_t *out_listener_id, uint64_t *out_source_id,
                            uint16_t *out_bound_port);
/* Publish connection/open only after a policy-protected transport (such as
 * TLS) has completed its handshake. Policy peers are withheld automatically at
 * accept time; returns 0 on first publication, 1 if already published. */
int flat_runtime_tcp_peer_publish_ready(FlatRuntime *runtime, uint64_t socket_id);
/* Snapshot bytes still queued for the peer socket; zero means fully flushed. */
int flat_runtime_tcp_peer_output_pending(FlatRuntime *runtime, uint64_t socket_id,
                                         size_t *out_pending_bytes);
int flat_runtime_tcp_peer_source(FlatRuntime *runtime, uint64_t socket_id,
                                 uint64_t *out_source_id);
/* Return an independently owned clone of the immutable listener policy that
 * was captured for this accepted peer. Caller releases it with release_policy.
 * Returns 1 when the peer has no policy, 0 when cloned, -1 on invalid/error. */
int flat_runtime_tcp_peer_policy_clone(FlatRuntime *runtime, uint64_t socket_id,
                                       void **out_policy,
                                       void (**out_release_policy)(void *));
/* Attach one runtime-owned opaque object to a live peer. Ownership transfers
 * only on return 0. Return 1 if an attachment already exists, -1 if invalid.
 * The attachment release callback runs exactly once during peer teardown. */
int flat_runtime_tcp_peer_attachment_set(FlatRuntime *runtime, uint64_t socket_id,
                                         void *attachment,
                                         void (*release_attachment)(void *));
/* Access a peer attachment while the TCP registry mutex protects its lifetime.
 * The callback runs under the registry mutex: it must not re-enter FlatRuntimeTcp,
 * invoke scheduler operations, or retain the borrowed attachment pointer.
 * Returns 0 when called, 1 when no attachment exists, -1 for invalid peer. */
typedef int (*FlatRuntimeTcpPeerAttachmentFn)(void *attachment, void *context);
int flat_runtime_tcp_peer_attachment_access(FlatRuntime *runtime, uint64_t socket_id,
                                         FlatRuntimeTcpPeerAttachmentFn callback,
                                         void *context);
int flat_runtime_tcp_listener_source(FlatRuntime *runtime, uint64_t listener_id,
                                     uint64_t *out_source_id);
int flat_runtime_tcp_listener_port(FlatRuntime *runtime, uint64_t listener_id,
                                   uint16_t *out_bound_port);
int flat_runtime_tcp_stop(FlatRuntime *runtime, uint64_t listener_id);
/* Queue exact bytes in order: 0=the complete fragment was accepted; 1=no bytes
 * from this call were accepted and the same fragment may be retried;
 * -1=invalid peer or fatal error. Internal TLS encryption backpressure after
 * acceptance is handled by the runtime and still returns 0. */
int flat_runtime_tcp_send(FlatRuntime *runtime, uint64_t socket_id,
                          const void *data, size_t length);
/* Half-close the write side after queued bytes drain. For TLS peers this
 * sends/flushed close_notify before the underlying TCP FIN. */
int flat_runtime_tcp_shutdown_write(FlatRuntime *runtime, uint64_t socket_id);
/* Immediate abort/teardown; does not wait for a TLS close_notify exchange. */
int flat_runtime_tcp_close(FlatRuntime *runtime, uint64_t socket_id);
/* Close every active TCP peer and stop every listener during runtime cancellation. */
int flat_runtime_tcp_close_all(FlatRuntime *runtime);
int flat_runtime_tcp_listener_state(FlatRuntime *runtime, uint64_t listener_id);
int flat_runtime_tcp_peer_state(FlatRuntime *runtime, uint64_t socket_id);
/* Notify the TCP registry that a socket receive event was consumed; resumes a
 * peer whose read side was paused by a WAIT-policy subscriber. */
void flat_runtime_tcp_event_consumed(FlatRuntimeTcp *tcp, uint64_t source_id);

/* Internal runtime lifecycle hooks. */
FlatRuntimeTcp *flat_runtime_tcp_create(FlatRuntime *runtime);
int flat_runtime_tcp_destroy(FlatRuntimeTcp *tcp);
FlatRuntimeTcp *flat_runtime_tcp_get(FlatRuntime *runtime);
int flat_runtime_allocate_socket_source_id(FlatRuntime *runtime, uint64_t *out_id);

#ifdef FLAT_RUNTIME_TESTING
/* Deterministically hold/release DNS resolver workers for queue-boundary tests. */
int flat_runtime_tcp_test_resolver_pause(FlatRuntime *runtime, int paused);
/* Hold resolver workers after dequeue and before getaddrinfo; test-only. */
int flat_runtime_tcp_test_resolver_active_pause(FlatRuntime *runtime, int paused);
int flat_runtime_tcp_test_resolver_active_count(FlatRuntime *runtime);
/* Pause after getaddrinfo completes but before candidates attach to the peer. */
int flat_runtime_tcp_test_resolver_attach_pause(FlatRuntime *runtime, int paused);
int flat_runtime_tcp_test_resolver_attach_count(FlatRuntime *runtime);
/* Pause a completed nonblocking connect callback before peer state changes. */
int flat_runtime_tcp_test_connect_event_pause(FlatRuntime *runtime, int paused);
int flat_runtime_tcp_test_connect_event_count(FlatRuntime *runtime);
/* Pause after one TLS address candidate fails and before the next is tried. */
int flat_runtime_tcp_test_candidate_transition_pause(FlatRuntime *runtime, int paused);
int flat_runtime_tcp_test_candidate_transition_count(FlatRuntime *runtime);
int flat_runtime_tcp_test_pending_timeout(FlatRuntime *runtime, uint32_t timeout_ms,
                                          uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_tcp_test_connect_fallback(FlatRuntime *runtime, uint16_t first_port,
                                           uint16_t second_port, uint32_t timeout_ms,
                                           uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_tcp_test_connect_fallback_attachment(FlatRuntime *runtime,
                                           uint16_t first_port, uint16_t second_port,
                                           uint32_t timeout_ms, void *attachment,
                                           void (*release_attachment)(void *),
                                           uint64_t *out_socket_id, uint64_t *out_source_id);
int flat_runtime_tcp_test_connect_fallback_addresses(FlatRuntime *runtime,
                                           const char *first_host, uint16_t first_port,
                                           const char *second_host, uint16_t second_port,
                                           uint32_t timeout_ms, void *attachment,
                                           void (*release_attachment)(void *),
                                           uint64_t *out_socket_id, uint64_t *out_source_id);
#endif

#ifdef __cplusplus
}
#endif
#endif
