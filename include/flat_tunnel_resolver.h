#ifndef FLAT_TUNNEL_RESOLVER_H
#define FLAT_TUNNEL_RESOLVER_H

#include "flat_tunnel_destination_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelResolver FlatTunnelResolver;

typedef enum FlatTunnelResolveStatus {
    FLAT_TUNNEL_RESOLVE_OK = 0,
    FLAT_TUNNEL_RESOLVE_NOT_FOUND = 1,
    FLAT_TUNNEL_RESOLVE_TIMEOUT = 2,
    FLAT_TUNNEL_RESOLVE_POLICY_DENIED = 3,
    FLAT_TUNNEL_RESOLVE_CANCELLED = 4
} FlatTunnelResolveStatus;

typedef enum FlatTunnelResolverSocketType {
    FLAT_TUNNEL_RESOLVER_STREAM = 0,
    FLAT_TUNNEL_RESOLVER_DATAGRAM = 1
} FlatTunnelResolverSocketType;

typedef struct FlatTunnelResolverConfig {
    unsigned worker_count;       /* 1..4 */
    size_t max_pending;          /* queued + active requests, 1..1024 */
    size_t max_addresses;        /* accepted unique addresses, 1..16 */
    FlatTunnelResolverSocketType socket_type; /* zero/default=stream; datagram for UDP */
    const FlatTunnelDestinationPolicy *policy; /* borrowed; must outlive resolver */
} FlatTunnelResolverConfig;

typedef struct FlatTunnelResolveResult {
    uint64_t request_id;
    FlatTunnelResolveStatus status;
    size_t address_count;
    FlatTcpAddress addresses[16];
} FlatTunnelResolveResult;

typedef void (*FlatTunnelResolverCompletion)(void *context,
                                              const FlatTunnelResolveResult *result);

FlatTunnelResolver *flat_tunnel_resolver_create(const FlatTunnelResolverConfig *config,
                                                 char *error, size_t error_capacity);
/* Submit validates hostname/port against policy before queuing DNS. timeout_ms
 * is an end-to-end deadline measured from submission. 0=accepted, 1=queue full,
 * -1=invalid/policy denied/internal error. */
int flat_tunnel_resolver_submit(FlatTunnelResolver *resolver,
                                const char *host, uint16_t port,
                                uint32_t timeout_ms, uint64_t *out_request_id);
/* Cancellation is best effort while getaddrinfo is executing. A cancelled
 * request never invokes completion. */
int flat_tunnel_resolver_cancel(FlatTunnelResolver *resolver, uint64_t request_id);
/* Deliver completed results on the caller's thread. Returns callbacks invoked. */
size_t flat_tunnel_resolver_poll(FlatTunnelResolver *resolver,
                                 size_t max_completions,
                                 FlatTunnelResolverCompletion completion,
                                 void *context);
size_t flat_tunnel_resolver_pending(const FlatTunnelResolver *resolver);
void flat_tunnel_resolver_destroy(FlatTunnelResolver *resolver);

#ifdef __cplusplus
}
#endif
#endif
