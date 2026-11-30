#ifndef FLAT_TUNNEL_DESTINATION_POLICY_H
#define FLAT_TUNNEL_DESTINATION_POLICY_H

#include "flat_tcp_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatTunnelPortRange {
    uint16_t first;
    uint16_t last;
} FlatTunnelPortRange;

typedef struct FlatTunnelDestinationPolicyConfig {
    /* Exact DNS names only; comparison is ASCII case-insensitive and ignores
     * one trailing dot. No wildcard or suffix matching is performed. */
    const char *const *allowed_hosts;
    size_t allowed_host_count;
    const FlatTunnelPortRange *allowed_ports;
    size_t allowed_port_count;
    /* Private ranges are denied by default. Loopback and link-local remain
     * denied unless their separate explicit switches are enabled. */
    int allow_private_addresses;
    int allow_loopback_addresses;
    int allow_link_local_addresses;
    int allow_ip_literals;
} FlatTunnelDestinationPolicyConfig;

typedef struct FlatTunnelDestinationPolicy FlatTunnelDestinationPolicy;

FlatTunnelDestinationPolicy *flat_tunnel_destination_policy_create(
    const FlatTunnelDestinationPolicyConfig *config,
    char *error, size_t error_capacity);
void flat_tunnel_destination_policy_destroy(FlatTunnelDestinationPolicy *policy);
/* Checks requested host and port. DNS names must match an exact allowlist
 * entry. Numeric IP literals are checked against address classification. */
int flat_tunnel_destination_policy_check_host(
    const FlatTunnelDestinationPolicy *policy,
    const unsigned char *host, size_t host_length, uint16_t port);
/* Must be called for each resolved address before connecting. Connect to the
 * exact checked numeric address; do not resolve the hostname a second time. */
int flat_tunnel_destination_policy_check_address(
    const FlatTunnelDestinationPolicy *policy,
    const FlatTcpAddress *address);

#ifdef __cplusplus
}
#endif
#endif
