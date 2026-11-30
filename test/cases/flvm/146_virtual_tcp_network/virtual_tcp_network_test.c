#include "flat_virtual_net.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

typedef struct NotifyState {
    unsigned calls;
    uint64_t last_id;
} NotifyState;

static void notified(void *user, uint64_t id) {
    NotifyState *state = (NotifyState *)user;
    state->calls++;
    state->last_id = id;
}

static int test_connect_stream_backpressure_and_half_close(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t listener = 0, client = 0, server = 0;
    uint16_t listener_port = 0, client_port = 0, local_port = 0, remote_port = 0;
    size_t pending = 0, length = 0;
    char local_host[32], remote_host[32];
    unsigned char out[8];
    NotifyState listener_events = {0, 0}, server_events = {0, 0}, client_events = {0, 0};
    static const unsigned char first[] = {'A', 'B', 'C', 'D'};
    static const unsigned char tail[] = {'E', 'F'};
    static const unsigned char reply[] = {'P', 'O', 'N', 'G'};

    memset(&config, 0, sizeof config);
    config.max_endpoints = 16;
    config.max_tcp_queued_bytes_per_peer = 4;
    config.ephemeral_port_first = 54000;
    config.ephemeral_port_last = 54010;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);

    CHECK(flat_virtual_net_tcp_listen(net, "server.local", 9000, 2,
          &listener, &listener_port) == FLAT_VIRTUAL_NET_OK);
    CHECK(listener_port == 9000);
    CHECK(flat_virtual_net_tcp_connect(net, "client.local", "server.local",
          listener_port, &client, &client_port) == FLAT_VIRTUAL_NET_OK);
    CHECK(client != 0 && client_port >= 54000);
    /* Registering after a connection is queued must replay listener readiness. */
    CHECK(flat_virtual_net_tcp_listener_set_notify(net, listener, notified,
          &listener_events) == FLAT_VIRTUAL_NET_OK);
    CHECK(listener_events.calls == 1 && listener_events.last_id == listener);
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 && pending == 1);
    CHECK(flat_virtual_net_tcp_accept(net, listener, &server,
          local_host, sizeof local_host, &local_port,
          remote_host, sizeof remote_host, &remote_port) == FLAT_VIRTUAL_NET_OK);
    CHECK(server != 0 && server != client);
    CHECK(strcmp(local_host, "server.local") == 0 && local_port == listener_port);
    CHECK(strcmp(remote_host, "client.local") == 0 && remote_port == client_port);
    /* Data sent before accept remains queued and is replayed to a late peer subscriber. */
    CHECK(flat_virtual_net_tcp_send(net, client, first, sizeof first) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peer_set_notify(net, server, notified,
          &server_events) == FLAT_VIRTUAL_NET_OK);
    CHECK(server_events.calls == 1 && server_events.last_id == server);
    CHECK(flat_virtual_net_tcp_peer_set_notify(net, client, notified,
          &client_events) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_send(net, client, tail, sizeof tail) ==
          FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_tcp_peek(net, server, out, 2, &length) == FLAT_VIRTUAL_NET_OK);
    CHECK(length == 2 && memcmp(out, "AB", 2) == 0);
    CHECK(flat_virtual_net_tcp_consume(net, server, 2) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_send(net, client, tail, sizeof tail) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peek(net, server, out, sizeof out, &length) == FLAT_VIRTUAL_NET_OK);
    CHECK(length == 4 && memcmp(out, "CDEF", 4) == 0);
    CHECK(flat_virtual_net_tcp_consume(net, server, 4) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peek(net, server, out, sizeof out, &length) == FLAT_VIRTUAL_NET_EMPTY);

    CHECK(flat_virtual_net_tcp_shutdown_write(net, client) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peer_state(net, server) == 2);
    CHECK(flat_virtual_net_tcp_peek(net, server, out, sizeof out, &length) == FLAT_VIRTUAL_NET_EOF);

    CHECK(flat_virtual_net_tcp_send(net, server, reply, sizeof reply) == FLAT_VIRTUAL_NET_OK);
    CHECK(client_events.calls == 1 && client_events.last_id == client);
    CHECK(flat_virtual_net_tcp_peek(net, client, out, sizeof out, &length) == FLAT_VIRTUAL_NET_OK);
    CHECK(length == sizeof reply && memcmp(out, reply, sizeof reply) == 0);
    CHECK(flat_virtual_net_tcp_consume(net, client, length) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_shutdown_write(net, server) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peek(net, client, out, sizeof out, &length) == FLAT_VIRTUAL_NET_EOF);

    CHECK(flat_virtual_net_tcp_close(net, client) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peer_state(net, server) == 4);
    CHECK(flat_virtual_net_tcp_peek(net, server, out, sizeof out, &length) == FLAT_VIRTUAL_NET_CLOSED);
    CHECK(flat_virtual_net_tcp_close(net, server) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_listener_state(net, listener) == 2);
    CHECK(flat_virtual_net_tcp_connect(net, "client.local", "server.local", 9000,
          &client, &client_port) == FLAT_VIRTUAL_NET_NO_ROUTE);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}

static int test_backlog_and_stop_pending_connections(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t listener = 0, first_client = 0, second_client = 0, accepted = 0;
    uint16_t bound = 0, first_port = 0, second_port = 0;
    size_t pending = 0;
    char local_host[32], remote_host[32];
    uint16_t local_port = 0, remote_port = 0;

    memset(&config, 0, sizeof config);
    config.max_endpoints = 8;
    config.ephemeral_port_first = 54100;
    config.ephemeral_port_last = 54110;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_tcp_listen(net, "0.0.0.0", 9100, 1,
          &listener, &bound) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_connect(net, "client-a", "node-a", bound,
          &first_client, &first_port) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_connect(net, "client-b", "node-a", bound,
          &second_client, &second_port) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 && pending == 1);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peer_state(net, first_client) == 4);
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 && pending == 0);
    CHECK(flat_virtual_net_tcp_accept(net, listener, &accepted,
          local_host, sizeof local_host, &local_port,
          remote_host, sizeof remote_host, &remote_port) == FLAT_VIRTUAL_NET_EMPTY);
    CHECK(flat_virtual_net_tcp_close(net, first_client) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}


static int test_network_wide_stream_budget(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t listener = 0, c1 = 0, c2 = 0, s1 = 0, s2 = 0;
    uint16_t bound = 0, p1 = 0, p2 = 0, lp = 0, rp = 0;
    char local[32], remote[32];
    unsigned char bytes[4] = {1, 2, 3, 4}, out[4], one = 9;
    size_t length = 0;

    memset(&config, 0, sizeof config);
    config.max_endpoints = 12;
    config.max_tcp_queued_bytes_per_peer = 4;
    config.max_tcp_queued_bytes_total = 4;
    config.ephemeral_port_first = 54200;
    config.ephemeral_port_last = 54210;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_tcp_listen(net, "budget-server", 9200, 2,
          &listener, &bound) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_connect(net, "budget-c1", "budget-server", bound,
          &c1, &p1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_connect(net, "budget-c2", "budget-server", bound,
          &c2, &p2) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_accept(net, listener, &s1, local, sizeof local,
          &lp, remote, sizeof remote, &rp) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_accept(net, listener, &s2, local, sizeof local,
          &lp, remote, sizeof remote, &rp) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_send(net, c1, bytes, sizeof bytes) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_send(net, c2, &one, 1) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_tcp_peek(net, s1, out, 2, &length) == FLAT_VIRTUAL_NET_OK);
    CHECK(length == 2 && memcmp(out, bytes, 2) == 0);
    CHECK(flat_virtual_net_tcp_consume(net, s1, 2) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_send(net, c2, &one, 1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_close(net, c1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_close(net, c2) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_close(net, s1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_close(net, s2) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}

int main(void) {
    CHECK(test_connect_stream_backpressure_and_half_close() == 0);
    CHECK(test_backlog_and_stop_pending_connections() == 0);
    CHECK(test_network_wide_stream_budget() == 0);
    puts("virtual-tcp-network-ok");
    return 0;
}
