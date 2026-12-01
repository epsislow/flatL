#include "flat_tunnel_resolver.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

typedef struct ResultState {
    unsigned calls;
    FlatTunnelResolveResult result;
} ResultState;

static void on_result(void *context, const FlatTunnelResolveResult *result) {
    ResultState *state = (ResultState *)context;
    state->calls++;
    state->result = *result;
}

static void pause_ms(unsigned ms) {
    double until = flat_time_monotonic_ms() + (double)ms;
    while (flat_time_monotonic_ms() < until) { }
}

int main(void) {
    FlatTunnelDestinationPolicyConfig policy_config;
    FlatTunnelPortRange ports = {1, 65535};
    const char *hosts[] = {"localhost"};
    FlatTunnelDestinationPolicy *policy;
    FlatTunnelResolverConfig config;
    FlatTunnelResolver *resolver;
    ResultState state;
    uint64_t request_id = 0, rejected_id = 0;
    unsigned i;

    CHECK(flat_tcp_platform_init() == 0);
    memset(&policy_config, 0, sizeof policy_config);
    policy_config.allowed_hosts = hosts;
    policy_config.allowed_host_count = 1;
    policy_config.allowed_ports = &ports;
    policy_config.allowed_port_count = 1;
    policy_config.allow_loopback_addresses = 1;
    policy = flat_tunnel_destination_policy_create(&policy_config, NULL, 0);
    CHECK(policy != NULL);

    memset(&config, 0, sizeof config);
    config.worker_count = 1;
    config.max_pending = 1;
    config.max_addresses = 16;
    config.socket_type = FLAT_TUNNEL_RESOLVER_DATAGRAM;
    config.policy = policy;
    resolver = flat_tunnel_resolver_create(&config, NULL, 0);
    CHECK(resolver != NULL);

    memset(&state, 0, sizeof state);
    CHECK(flat_tunnel_resolver_submit(resolver, "localhost", 9000, 5000, &request_id) == 0);
    CHECK(request_id != 0);
    CHECK(flat_tunnel_resolver_pending(resolver) == 1);
    /* Queue capacity is reserved before workers finish, not after DNS returns. */
    CHECK(flat_tunnel_resolver_submit(resolver, "localhost", 9001, 5000, &rejected_id) == 1);
    CHECK(rejected_id == 0);
    /* A hostname outside the exact allowlist is rejected before DNS work. */
    CHECK(flat_tunnel_resolver_submit(resolver, "not-allowed.invalid", 9000, 5000, &rejected_id) == -1);

    for (i = 0; i < 2500 && !state.calls; ++i) {
        (void)flat_tunnel_resolver_poll(resolver, 1, on_result, &state);
        pause_ms(2);
    }
    CHECK(state.calls == 1);
    CHECK(state.result.request_id == request_id);
    CHECK(state.result.status == FLAT_TUNNEL_RESOLVE_OK);
    CHECK(state.result.address_count >= 1 && state.result.address_count <= 16);
    for (i = 0; i < state.result.address_count; ++i) {
        const FlatTcpAddress *address = &state.result.addresses[i];
        CHECK(address->port == 9000);
        CHECK(flat_tunnel_destination_policy_check_address(policy, address) == 1);
        CHECK(address->family == 4 || address->family == 6);
    }
    CHECK(flat_tunnel_resolver_pending(resolver) == 0);

    flat_tunnel_resolver_destroy(resolver);
    flat_tunnel_destination_policy_destroy(policy);
    (void)flat_tcp_platform_cleanup();
    puts("tunnel-udp-dns-resolver-validated");
    return 0;
}
