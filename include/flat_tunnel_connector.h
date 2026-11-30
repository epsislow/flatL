#ifndef FLAT_TUNNEL_CONNECTOR_H
#define FLAT_TUNNEL_CONNECTOR_H

#include "flat_tunnel_resolver.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelConnector FlatTunnelConnector;

typedef enum FlatTunnelConnectStatus {
    FLAT_TUNNEL_CONNECT_IDLE = 0,
    FLAT_TUNNEL_CONNECTING = 1,
    FLAT_TUNNEL_CONNECTED = 2,
    FLAT_TUNNEL_CONNECT_FAILED = 3,
    FLAT_TUNNEL_CONNECT_TIMEOUT = 4,
    FLAT_TUNNEL_CONNECT_CANCELLED = 5,
    FLAT_TUNNEL_CONNECT_TAKEN = 6
} FlatTunnelConnectStatus;

/* A connector consumes only the numeric addresses returned by a successful,
 * policy-checked resolver result. It never accepts a hostname or performs DNS. */
/* policy is borrowed and must outlive the connector. The connector rechecks
 * every supplied numeric address so a fabricated/stale result cannot bypass
 * the destination policy. */
FlatTunnelConnector *flat_tunnel_connector_create(
    const FlatTunnelDestinationPolicy *policy);
/* Start once. timeout_ms is an end-to-end deadline (1..300000). */
int flat_tunnel_connector_start(FlatTunnelConnector *connector,
                                const FlatTunnelResolveResult *resolved,
                                uint32_t timeout_ms);
/* Wait up to wait_ms for progress (0 is nonblocking). Returns current status. */
FlatTunnelConnectStatus flat_tunnel_connector_poll(FlatTunnelConnector *connector,
                                                    uint32_t wait_ms);
FlatTunnelConnectStatus flat_tunnel_connector_status(const FlatTunnelConnector *connector);
/* Transfer the connected descriptor to the caller; ownership passes on success. */
int flat_tunnel_connector_take_socket(FlatTunnelConnector *connector,
                                      FlatTcpDescriptor *out_socket,
                                      FlatTcpAddress *out_remote_address);
void flat_tunnel_connector_cancel(FlatTunnelConnector *connector);
void flat_tunnel_connector_destroy(FlatTunnelConnector *connector);

#ifdef __cplusplus
}
#endif
#endif
