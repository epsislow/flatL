#include "flat_tunnel_tcp_open.h"
#include "flat_tcp_transport.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

typedef struct TestState {
    int called;
    FlatTunnelTcpOpenStatus status;
    FlatTcpDescriptor socket;
    FlatTcpAddress remote;
} TestState;

static void on_close(void *context, uint64_t peer, uint32_t channel) {
    TestState *state = (TestState *)context;
    if (peer == 77 && channel == 9 && state->socket != FLAT_TCP_INVALID_DESCRIPTOR) {
        (void)flat_tcp_socket_close(state->socket);
        state->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    }
}

static void on_result(void *context, uint64_t peer, uint32_t channel,
                      FlatTunnelTcpOpenStatus status, const char *error,
                      FlatTcpDescriptor socket, const FlatTcpAddress *remote) {
    TestState *state = (TestState *)context;
    (void)error;
    if (peer != 77 || channel != 9) return;
    state->called++;
    state->status = status;
    state->socket = socket;
    if (remote) state->remote = *remote;
}

static void pause_ms(unsigned ms) { double until = flat_time_monotonic_ms() + (double)ms; while (flat_time_monotonic_ms() < until) { } }

int main(void) {
    FlatTcpAddress bind_address, bound;
    FlatTcpDescriptor listener = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor accepted = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTunnelDestinationPolicyConfig policy_config;
    FlatTunnelPortRange port_range;
    FlatTunnelDestinationPolicy *policy;
    FlatTunnelTcpOpenConfig config;
    FlatTunnelTcpOpenCallbacks callbacks;
    FlatTunnelTcpOpenManager *manager;
    FlatTunnelMessage message;
    TestState state;
    unsigned i;
    CHECK(flat_tcp_platform_init() == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &bind_address) == 0);
    CHECK(flat_tcp_socket_listen(&bind_address, 8, &listener, &bound) == 0);
    memset(&policy_config, 0, sizeof policy_config);
    port_range.first = bound.port; port_range.last = bound.port;
    policy_config.allowed_hosts = (const char *const[]){"localhost"};
    policy_config.allowed_host_count = 1;
    policy_config.allowed_ports = &port_range;
    policy_config.allowed_port_count = 1;
    policy_config.allow_loopback_addresses = 1;
    policy = flat_tunnel_destination_policy_create(&policy_config, NULL, 0);
    CHECK(policy != NULL);
    memset(&config, 0, sizeof config);
    config.resolver_workers = 1;
    config.max_pending = 8;
    config.max_channels = 8;
    config.timeout_ms = 5000;
    memset(&state, 0, sizeof state);
    state.socket = FLAT_TCP_INVALID_DESCRIPTOR;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.on_result = on_result;
    callbacks.on_channel_close = on_close;
    manager = flat_tunnel_tcp_open_create(policy, &config, &callbacks, &state);
    CHECK(manager != NULL);
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_OPEN;
    message.channel_id = 9;
    message.host = (const unsigned char *)"localhost";
    message.host_length = 9;
    message.port = bound.port;
    CHECK(flat_tunnel_tcp_open_submit(manager, 77, &message) == 0);
    CHECK(flat_tunnel_tcp_open_pending(manager) == 1);
    CHECK(flat_tunnel_tcp_open_submit(manager, 77, &message) == 1);
    for (i = 0; i < 2000 && !state.called; ++i) {
        (void)flat_tunnel_tcp_open_poll(manager, 0);
        pause_ms(2);
    }
    CHECK(state.called == 1);
    CHECK(state.status == FLAT_TUNNEL_TCP_OPEN_OK);
    CHECK(state.socket != FLAT_TCP_INVALID_DESCRIPTOR);
    CHECK(state.remote.port == bound.port);
    CHECK(flat_tunnel_tcp_open_pending(manager) == 0);
    CHECK(flat_tunnel_tcp_open_channels(manager) == 1);
    CHECK(flat_tunnel_tcp_open_submit(manager, 77, &message) == 1);
    CHECK(flat_tcp_socket_accept(listener, &accepted, NULL) == 0);
    CHECK(flat_tcp_socket_close(accepted) == 0);
    flat_tunnel_tcp_open_close_channel(manager, 77, 9);
    CHECK(state.socket == FLAT_TCP_INVALID_DESCRIPTOR);
    /* A pending channel is removed on peer close; late DNS completion is ignored. */
    state.called = 0;
    CHECK(flat_tunnel_tcp_open_submit(manager, 77, &message) == 0);
    flat_tunnel_tcp_open_peer_closed(manager, 77);
    CHECK(flat_tunnel_tcp_open_pending(manager) == 0);
    for (i = 0; i < 50; ++i) {
        (void)flat_tunnel_tcp_open_poll(manager, 0);
        pause_ms(2);
    }
    CHECK(state.called == 0);
    CHECK(flat_tunnel_tcp_open_channels(manager) == 0);
    flat_tunnel_tcp_open_destroy(manager);
    flat_tunnel_destination_policy_destroy(policy);
    CHECK(flat_tcp_socket_close(listener) == 0);
    CHECK(flat_tcp_platform_cleanup() == 0);
    puts("tunnel-tcp-open-manager-validated");
    return 0;
}
