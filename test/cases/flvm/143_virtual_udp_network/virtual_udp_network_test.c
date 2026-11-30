#include "flat_virtual_net.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

static int test_bind_route_and_metadata(void) {
    FlatVirtualNet *net = flat_virtual_net_create(NULL);
    uint64_t a = 0, b = 0;
    uint16_t ap = 0, bp = 0, remote_port = 0;
    unsigned char received[32];
    size_t received_length = 0;
    char remote_host[FLAT_VIRTUAL_NET_HOST_MAX + 1u];
    static const unsigned char message[] = { 0x00, 0x41, 0x00, 0xff };
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "10.1.0.1", 4100, &a, &ap) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_udp_bind(net, "10.1.0.2", 4200, &b, &bp) == FLAT_VIRTUAL_NET_OK);
    CHECK(ap == 4100 && bp == 4200 && a != b);
    CHECK(flat_virtual_net_udp_send_to(net, a, "10.1.0.2", bp,
                                       message, sizeof message) == FLAT_VIRTUAL_NET_OK);
    CHECK(flat_virtual_net_udp_receive_from(net, b, received, sizeof received,
          &received_length, remote_host, sizeof remote_host, &remote_port) == FLAT_VIRTUAL_NET_OK);
    CHECK(received_length == sizeof message);
    CHECK(memcmp(received, message, sizeof message) == 0);
    CHECK(strcmp(remote_host, "10.1.0.1") == 0 && remote_port == ap);
    CHECK(flat_virtual_net_destroy(net) == FLAT_VIRTUAL_NET_OK);
    return 0;
}

static int test_zero_length_and_fifo(void) {
    FlatVirtualNet *net = flat_virtual_net_create(NULL);
    uint64_t sender = 0, receiver = 0;
    uint16_t sender_port = 0, receiver_port = 0, remote_port = 0;
    size_t length = 99, pending = 0, bytes = 99;
    char remote[32];
    unsigned char out[8];
    const unsigned char first[] = { 'a' };
    const unsigned char second[] = { 'b', 'c' };
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "node-a", 1001, &sender, &sender_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "node-b", 1002, &receiver, &receiver_port) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "node-b", receiver_port, NULL, 0) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "node-b", receiver_port, first, sizeof first) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "node-b", receiver_port, second, sizeof second) == 0);
    CHECK(flat_virtual_net_udp_pending(net, receiver, &pending, &bytes) == 0);
    CHECK(pending == 3 && bytes == 3);
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(length == 0 && remote_port == sender_port);
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(length == 1 && out[0] == 'a');
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(length == 2 && out[0] == 'b' && out[1] == 'c');
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == FLAT_VIRTUAL_NET_EMPTY);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

static int test_wildcard_and_ephemeral_bind(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t server = 0, client = 0;
    uint16_t server_port = 0, client_port = 0, remote_port = 0;
    char remote[32];
    unsigned char byte = 0, value = 7;
    size_t length = 0;
    memset(&config, 0, sizeof config);
    config.max_endpoints = 4;
    config.ephemeral_port_first = 53000;
    config.ephemeral_port_last = 53001;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "0.0.0.0", 53010, &server, &server_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "client.local", 0, &client, &client_port) == 0);
    CHECK(client_port == 53000);
    CHECK(flat_virtual_net_udp_send_to(net, client, "192.0.2.44", server_port,
                                       &value, 1) == 0);
    CHECK(flat_virtual_net_udp_receive_from(net, server, &byte, 1, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(length == 1 && byte == value && remote_port == client_port);
    CHECK(strcmp(remote, "client.local") == 0);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

static int test_conflicts_and_queue_backpressure(void) {
    FlatVirtualNetConfig config;
    FlatVirtualNet *net;
    uint64_t sender = 0, receiver = 0, duplicate = 0;
    uint16_t sender_port = 0, receiver_port = 0, duplicate_port = 0;
    unsigned char byte = 1;
    size_t length = 0;
    char remote[32];
    uint16_t remote_port = 0;
    memset(&config, 0, sizeof config);
    config.max_endpoints = 2;
    config.max_queued_datagrams_per_endpoint = 1;
    config.max_queued_bytes_per_endpoint = 4;
    net = flat_virtual_net_create(&config);
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "host-a", 7001, &sender, &sender_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "host-b", 7002, &receiver, &receiver_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "*", 7002, &duplicate, &duplicate_port) == FLAT_VIRTUAL_NET_ADDRESS_IN_USE);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "host-b", receiver_port, &byte, 1) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "host-b", receiver_port, &byte, 1) == FLAT_VIRTUAL_NET_BACKPRESSURE);
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, &byte, 1, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "host-b", receiver_port, &byte, 1) == 0);
    CHECK(flat_virtual_net_udp_close(net, receiver) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "host-b", receiver_port, &byte, 1) == FLAT_VIRTUAL_NET_NO_ROUTE);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

static int test_truncation_discards_packet_and_recovers(void) {
    FlatVirtualNet *net = flat_virtual_net_create(NULL);
    uint64_t sender = 0, receiver = 0;
    uint16_t sender_port = 0, receiver_port = 0, remote_port = 0;
    unsigned char large[] = { 1, 2, 3, 4 }, small[] = { 9 }, out[2];
    size_t length = 0;
    char remote[32];
    CHECK(net != NULL);
    CHECK(flat_virtual_net_udp_bind(net, "a", 1, &sender, &sender_port) == 0);
    CHECK(flat_virtual_net_udp_bind(net, "b", 2, &receiver, &receiver_port) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "b", receiver_port, large, sizeof large) == 0);
    CHECK(flat_virtual_net_udp_send_to(net, sender, "b", receiver_port, small, sizeof small) == 0);
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == FLAT_VIRTUAL_NET_TRUNCATED);
    CHECK(length == sizeof large);
    CHECK(flat_virtual_net_udp_receive_from(net, receiver, out, sizeof out, &length,
          remote, sizeof remote, &remote_port) == 0);
    CHECK(length == 1 && out[0] == 9);
    CHECK(flat_virtual_net_destroy(net) == 0);
    return 0;
}

int main(void) {
    CHECK(test_bind_route_and_metadata() == 0);
    CHECK(test_zero_length_and_fifo() == 0);
    CHECK(test_wildcard_and_ephemeral_bind() == 0);
    CHECK(test_conflicts_and_queue_backpressure() == 0);
    CHECK(test_truncation_discards_packet_and_recovers() == 0);
    puts("virtual-udp-network-ok");
    return 0;
}
