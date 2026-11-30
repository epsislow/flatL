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


static int test_configured_maximum_backlog(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t listener = 0;
    uint16_t bound = 0;
    size_t pending = 0;
    uint64_t clients[3];
    uint16_t ports[3];
    unsigned i;

    memset(&config, 0, sizeof config);
    config.max_endpoints = 16;
    config.max_tcp_backlog = 2;
    config.ephemeral_port_first = 54400;
    config.ephemeral_port_last = 54420;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    /* The caller asks for a larger backlog; the simulator setting caps it. */
    CHECK(flat_virtual_net_tcp_listen(net, "backlog-server", 9400, 10,
          &listener, &bound) == FLAT_VIRTUAL_NET_OK);
    for (i = 0; i < 2; ++i)
        CHECK(flat_virtual_net_tcp_connect(net, i ? "backlog-b" : "backlog-a",
              "backlog-server", bound, &clients[i], &ports[i]) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_connect(net, "backlog-c", "backlog-server", bound,
          &clients[2], &ports[2]) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 && pending == 2);
    for (i = 0; i < 2; ++i) CHECK(flat_virtual_net_tcp_close(net, clients[i]) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}

static int test_multi_client_isolation_and_listener_lifecycle(void) {
    enum { CLIENTS = 24, CHURN = 100 };
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t listener = 0, clients[CLIENTS], servers[CLIENTS];
    uint16_t bound = 0, client_ports[CLIENTS], local_port = 0, remote_port = 0;
    char local_host[32], remote_host[32];
    unsigned char sent[4], received[4], reply;
    size_t pending = 0, length = 0;
    unsigned i;
    uint64_t oldest_stopped = 0, newest_stopped = 0;

    memset(&config, 0, sizeof config);
    config.max_endpoints = 64;
    config.max_tcp_queued_bytes_per_peer = 64;
    config.max_tcp_queued_bytes_total = 4096;
    config.ephemeral_port_first = 54300;
    config.ephemeral_port_last = 54399;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_tcp_listen(net, "multi-server", 9300, CLIENTS,
          &listener, &bound) == FLAT_VIRTUAL_NET_OK);
    CHECK(bound == 9300);

    /* Establish many independent clients before accepting any of them. */
    for (i = 0; i < CLIENTS; ++i) {
        char host[32];
        (void)snprintf(host, sizeof host, "multi-client-%u", i);
        CHECK(flat_virtual_net_tcp_connect(net, host, "multi-server", bound,
              &clients[i], &client_ports[i]) == FLAT_VIRTUAL_NET_OK);
        CHECK(clients[i] != 0 && client_ports[i] != 0);
    }
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 &&
          pending == CLIENTS);
    for (i = 0; i < CLIENTS; ++i) {
        CHECK(flat_virtual_net_tcp_accept(net, listener, &servers[i],
              local_host, sizeof local_host, &local_port,
              remote_host, sizeof remote_host, &remote_port) == FLAT_VIRTUAL_NET_OK);
        CHECK(servers[i] != 0 && servers[i] != clients[i]);
        CHECK(strcmp(local_host, "multi-server") == 0 && local_port == bound);
        CHECK(remote_port == client_ports[i]);
    }
    CHECK(flat_virtual_net_tcp_pending_accepts(net, listener, &pending) == 0 && pending == 0);

    /* Every client has an isolated stream; interleaved writes cannot cross peers. */
    for (i = 0; i < CLIENTS; ++i) {
        sent[0] = (unsigned char)i;
        sent[1] = (unsigned char)(i ^ 0x55u);
        sent[2] = 0;
        sent[3] = (unsigned char)(255u - i);
        CHECK(flat_virtual_net_tcp_send(net, clients[i], sent, sizeof sent) ==
              FLAT_VIRTUAL_NET_OK);
    }
    for (i = 0; i < CLIENTS; ++i) {
        CHECK(flat_virtual_net_tcp_peek(net, servers[i], received, sizeof received,
              &length) == FLAT_VIRTUAL_NET_OK);
        CHECK(length == sizeof received);
        CHECK(received[0] == (unsigned char)i);
        CHECK(received[1] == (unsigned char)(i ^ 0x55u));
        CHECK(received[2] == 0);
        CHECK(received[3] == (unsigned char)(255u - i));
        CHECK(flat_virtual_net_tcp_consume(net, servers[i], length) ==
              FLAT_VIRTUAL_NET_OK);
        reply = (unsigned char)(i + 1u);
        CHECK(flat_virtual_net_tcp_send(net, servers[i], &reply, 1) ==
              FLAT_VIRTUAL_NET_OK);
    }
    for (i = 0; i < CLIENTS; ++i) {
        CHECK(flat_virtual_net_tcp_peek(net, clients[i], &reply, 1, &length) ==
              FLAT_VIRTUAL_NET_OK);
        CHECK(length == 1 && reply == (unsigned char)(i + 1u));
        CHECK(flat_virtual_net_tcp_consume(net, clients[i], 1) == FLAT_VIRTUAL_NET_OK);
    }

    /* Closing one connection must not disturb any other accepted connection. */
    CHECK(flat_virtual_net_tcp_close(net, clients[0]) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peer_state(net, servers[0]) == 4);
    CHECK(flat_virtual_net_tcp_send(net, clients[1], "x", 1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peek(net, servers[1], received, sizeof received,
          &length) == FLAT_VIRTUAL_NET_OK && length == 1 && received[0] == 'x');
    CHECK(flat_virtual_net_tcp_consume(net, servers[1], 1) == FLAT_VIRTUAL_NET_OK);

    /* Stopping the listener rejects future connects but accepted peers survive. */
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_listener_state(net, listener) == 2);
    CHECK(flat_virtual_net_tcp_connect(net, "late-client", "multi-server", bound,
          &clients[0], &client_ports[0]) == FLAT_VIRTUAL_NET_NO_ROUTE);
    CHECK(flat_virtual_net_tcp_send(net, clients[1], "y", 1) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_peek(net, servers[1], received, sizeof received,
          &length) == FLAT_VIRTUAL_NET_OK && length == 1 && received[0] == 'y');
    CHECK(flat_virtual_net_tcp_consume(net, servers[1], 1) == FLAT_VIRTUAL_NET_OK);

    for (i = 0; i < CLIENTS; ++i) {
        if (i != 0) CHECK(flat_virtual_net_tcp_close(net, clients[i]) == FLAT_VIRTUAL_NET_OK);
        CHECK(flat_virtual_net_tcp_close(net, servers[i]) == FLAT_VIRTUAL_NET_OK);
    }

    /* Repeated listen/stop cycles must release handle capacity, not leak it. */
    for (i = 0; i < CHURN; ++i) {
        uint64_t id = 0;
        uint16_t port = 0;
        CHECK(flat_virtual_net_tcp_listen(net, "churn-server", 9301, 1,
              &id, &port) == FLAT_VIRTUAL_NET_OK);
        CHECK(port == 9301 && id != 0);
        CHECK(flat_virtual_net_tcp_stop(net, id) == FLAT_VIRTUAL_NET_OK);
        if (i == 0) oldest_stopped = id;
        newest_stopped = id;
    }
    CHECK(flat_virtual_net_tcp_listener_state(net, newest_stopped) == 2);
    /* History is deliberately bounded; old IDs eventually become unknown. */
    CHECK(flat_virtual_net_tcp_listener_state(net, oldest_stopped) == 0);
    CHECK(flat_virtual_net_tcp_listen(net, "churn-server", 9301, 1,
          &listener, &bound) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}

int main(void) {
    CHECK(test_connect_stream_backpressure_and_half_close() == 0);
    CHECK(test_backlog_and_stop_pending_connections() == 0);
    CHECK(test_configured_maximum_backlog() == 0);
    CHECK(test_network_wide_stream_budget() == 0);
    CHECK(test_multi_client_isolation_and_listener_lifecycle() == 0);
    puts("virtual-tcp-network-ok");
    return 0;
}
