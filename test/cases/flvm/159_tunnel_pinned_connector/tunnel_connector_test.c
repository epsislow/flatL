#include "flat_tunnel_connector.h"
#include "flat_tcp_transport.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

int main(void) {
    FlatTcpAddress bind_address, bound, remote, candidates[2];
    FlatTcpDescriptor listener = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor accepted = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor connected = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTunnelResolveResult result;
    FlatTunnelDestinationPolicyConfig policy_config;
    FlatTunnelPortRange allowed_port;
    FlatTunnelDestinationPolicy *policy;
    FlatTunnelConnector *connector;
    FlatTunnelConnectStatus status = FLAT_TUNNEL_CONNECT_IDLE;
    unsigned i;
    CHECK(flat_tcp_platform_init() == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &bind_address) == 0);
    CHECK(flat_tcp_socket_listen(&bind_address, 8, &listener, &bound) == 0);
    CHECK(bound.port != 0);
    memset(&policy_config, 0, sizeof policy_config);
    allowed_port.first = bound.port; allowed_port.last = bound.port;
    policy_config.allowed_ports = &allowed_port;
    policy_config.allowed_port_count = 1;
    policy_config.allow_loopback_addresses = 1;
    policy = flat_tunnel_destination_policy_create(&policy_config, NULL, 0);
    CHECK(policy != NULL);
    memset(&result, 0, sizeof result);
    result.status = FLAT_TUNNEL_RESOLVE_OK;
    result.address_count = 2;
    memset(candidates, 0, sizeof candidates);
    candidates[0].family = 4;
    candidates[0].address[0] = 127; candidates[0].address[3] = 2;
    candidates[0].port = bound.port; /* refused candidate, same authorized port */
    candidates[1].family = 4;
    candidates[1].address[0] = 127; candidates[1].address[3] = 1;
    candidates[1].port = bound.port;
    memcpy(result.addresses, candidates, sizeof candidates);
    connector = flat_tunnel_connector_create(policy);
    CHECK(connector != NULL);
    CHECK(flat_tunnel_connector_start(connector, &result, 3000) == 0);
    for (i = 0; i < 1000 && status != FLAT_TUNNEL_CONNECTED; ++i)
        status = flat_tunnel_connector_poll(connector, 5);
    CHECK(status == FLAT_TUNNEL_CONNECTED);
    CHECK(flat_tunnel_connector_take_socket(connector, &connected, &remote) == 0);
    CHECK(connected != FLAT_TCP_INVALID_DESCRIPTOR);
    CHECK(remote.family == 4 && remote.port == bound.port && remote.address[0] == 127 && remote.address[3] == 1);
    CHECK(flat_tunnel_connector_status(connector) == FLAT_TUNNEL_CONNECT_TAKEN);
    for (i = 0; i < 1000 && accepted == FLAT_TCP_INVALID_DESCRIPTOR; ++i) {
        if (flat_tcp_socket_accept(listener, &accepted, NULL) == 0) break;
        pause_ms(1);
    }
    CHECK(accepted != FLAT_TCP_INVALID_DESCRIPTOR);
    CHECK(flat_tcp_socket_close(accepted) == 0);
    CHECK(flat_tcp_socket_close(connected) == 0);
    flat_tunnel_connector_destroy(connector);
    CHECK(flat_tcp_socket_close(listener) == 0);


    /* A resolver failure or empty result can never be used to open a socket. */
    connector = flat_tunnel_connector_create(policy);
    CHECK(connector != NULL);
    result.status = FLAT_TUNNEL_RESOLVE_POLICY_DENIED;
    CHECK(flat_tunnel_connector_start(connector, &result, 1000) == -1);
    result.status = FLAT_TUNNEL_RESOLVE_OK;
    result.addresses[0].address[0] = 10; /* forged private candidate is rejected */
    CHECK(flat_tunnel_connector_start(connector, &result, 1000) == -1);
    CHECK(flat_tunnel_connector_status(connector) == FLAT_TUNNEL_CONNECT_IDLE);
    flat_tunnel_connector_destroy(connector);
    flat_tunnel_destination_policy_destroy(policy);
    CHECK(flat_tcp_platform_cleanup() == 0);
    puts("tunnel-connector-validated");
    return 0;
}
