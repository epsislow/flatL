#include "flat_virtual_net.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

static int test_udp_stats_and_backpressure(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNetStats stats;
    FlatVirtualNet *net;
    uint64_t sender = 0, receiver = 0;
    uint16_t sender_port = 0, receiver_port = 0;
    const unsigned char payload[] = { 'u', 'd', 'p' };

    memset(&config, 0, sizeof config);
    config.max_endpoints = 8;
    config.max_queued_datagrams_per_endpoint = 1;
    config.max_queued_bytes_per_endpoint = 8;
    config.max_tcp_queued_bytes_per_peer = 4;
    config.max_tcp_queued_bytes_total = 16;
    config.max_tcp_backlog = 2;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "sender", 9001, &sender, &sender_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "receiver", 9002, &receiver, &receiver_port) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "receiver", receiver_port,
                                       payload, sizeof payload) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "receiver", receiver_port,
                                       payload, sizeof payload) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_get_stats(net, &stats) == 0);
    CHECK(stats.udp_endpoints == 2);
    CHECK(stats.udp_queued_datagrams == 1);
    CHECK(stats.udp_queued_bytes == sizeof payload);
    CHECK(stats.udp_backpressure_events == 1);
    CHECK(stats.limit_endpoints == 8);
    CHECK(stats.limit_udp_datagrams_per_endpoint == 1);
    CHECK(stats.limit_udp_bytes_per_endpoint == 8);
    CHECK(flat_virtual_net_udp_close(net, sender) == 0);
    CHECK(flat_virtual_net_udp_close(net, receiver) == 0);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

static int test_tcp_stats_and_backpressure(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNetStats stats;
    FlatVirtualNet *net;
    uint64_t listener = 0, client = 0, server = 0;
    uint16_t listener_port = 0, client_port = 0, local_port = 0, remote_port = 0;
    char local_host[32], remote_host[32];
    const unsigned char payload[] = { 't', 'c', 'p', '!' };
    const unsigned char extra = '?';
    unsigned char received[8];
    size_t received_length = 0;

    memset(&config, 0, sizeof config);
    config.max_endpoints = 8;
    config.max_tcp_queued_bytes_per_peer = sizeof payload;
    config.max_tcp_queued_bytes_total = 16;
    config.max_tcp_backlog = 2;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_tcp_listen(net, "server", 9010, 2,
          &listener, &listener_port) == 0);
    CHECK(flat_virtual_net_tcp_connect(net, "client", "server", listener_port,
          &client, &client_port) == 0);
    CHECK(flat_virtual_net_get_stats(net, &stats) == 0);
    CHECK(stats.tcp_listeners == 1);
    CHECK(stats.tcp_peers == 2);
    CHECK(stats.tcp_pending_accepts == 1);
    CHECK(stats.limit_tcp_backlog == 2);
    CHECK(flat_virtual_net_tcp_accept(net, listener, &server,
          local_host, sizeof local_host, &local_port,
          remote_host, sizeof remote_host, &remote_port) == 0);
    CHECK(flat_virtual_net_tcp_send(net, client, payload, sizeof payload) == 0);
    CHECK(flat_virtual_net_tcp_send(net, client, &extra, 1) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_get_stats(net, &stats) == 0);
    CHECK(stats.tcp_listeners == 1);
    CHECK(stats.tcp_peers == 2);
    CHECK(stats.tcp_pending_accepts == 0);
    CHECK(stats.tcp_queued_bytes == sizeof payload);
    CHECK(stats.tcp_backpressure_events == 1);
    CHECK(stats.limit_tcp_bytes_per_peer == sizeof payload);
    CHECK(stats.limit_tcp_bytes_total == 16);
    CHECK(flat_virtual_net_tcp_peek(net, server, received, sizeof received,
                                    &received_length) == 0);
    CHECK(received_length == sizeof payload);
    CHECK(flat_virtual_net_tcp_consume(net, server, received_length) == 0);
    CHECK(flat_virtual_net_get_stats(net, &stats) == 0);
    CHECK(stats.tcp_queued_bytes == 0);
    CHECK(flat_virtual_net_tcp_close(net, client) == 0);
    CHECK(flat_virtual_net_tcp_close(net, server) == 0);
    CHECK(flat_virtual_net_tcp_stop(net, listener) == 0);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

int main(void) {
    if (test_udp_stats_and_backpressure() != 0) return 1;
    if (test_tcp_stats_and_backpressure() != 0) return 1;
    puts("virtual-network-stats-ok");
    return 0;
}
