#include "flat_tunnel_udp_bridge.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)

typedef struct Capture {
    unsigned bound_port;
    unsigned datagrams;
    unsigned char data[FLAT_TUNNEL_UDP_DATAGRAM_MAX];
    size_t length;
    int backpressure_once;
    unsigned dropped;
} Capture;

static int send_message(void *context, uint64_t peer, const FlatTunnelMessage *m) {
    Capture *c = (Capture *)context;
    (void)peer;
    if (m->type == FLAT_TUNNEL_UDP_BOUND) {
        if (m->status == 0) c->bound_port = m->port;
        return 0;
    }
    if (m->type == FLAT_TUNNEL_UDP_DATAGRAM) {
        if (c->backpressure_once) { c->backpressure_once = 0; return -2; }
        if (m->data_length > sizeof c->data) return -1;
        if (m->data_length) memcpy(c->data, m->data, m->data_length);
        c->length = m->data_length; ++c->datagrams;
        return 0;
    }
    return 0;
}

static void on_event(void *context, uint64_t peer, uint32_t channel,
                     const char *event, const char *error) {
    Capture *c = (Capture *)context;
    (void)peer; (void)channel; (void)error;
    if (event && strcmp(event, "datagram-dropped") == 0) ++c->dropped;
}

static void pause_ms(void) {
#ifdef _WIN32
    Sleep(1);
#else
    struct timespec ts = {0, 1000000}; nanosleep(&ts, NULL);
#endif
}

int main(void) {
    FlatTunnelDestinationPolicyConfig pc;
    FlatTunnelPortRange ports = {1, 65535};
    const char *allowed_hosts[] = {"localhost"};
    FlatTunnelDestinationPolicy *policy;
    FlatTunnelUdpBridgeConfig cfg;
    FlatTunnelUdpBridgeCallbacks cb;
    FlatTunnelUdpBridge *bridge;
    FlatUdpDescriptor sender = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress bind_address, sender_address, target;
    FlatTunnelMessage m;
    Capture capture;
    unsigned char received[64];
    long n;
    unsigned i;
    char error[128];

    memset(&pc, 0, sizeof pc);
    pc.allowed_hosts = allowed_hosts; pc.allowed_host_count = 1;
    pc.allowed_ports = &ports; pc.allowed_port_count = 1;
    pc.allow_ip_literals = 1; pc.allow_loopback_addresses = 1;
    policy = flat_tunnel_destination_policy_create(&pc, error, sizeof error);
    CHECK(policy != NULL);
    CHECK(flat_udp_platform_init() == 0);

    memset(&cfg, 0, sizeof cfg);
    cfg.max_sockets = 4; cfg.max_sockets_per_peer = 2;
    cfg.max_datagrams_per_poll = 1; cfg.max_datagram_bytes = 2048;
    cfg.dns_workers = 1; cfg.dns_max_pending = 4; cfg.dns_timeout_ms = 5000;
    memset(&cb, 0, sizeof cb); cb.send_message = send_message; cb.on_channel_event = on_event;
    memset(&capture, 0, sizeof capture);
    bridge = flat_tunnel_udp_bridge_create(policy, &cfg, &cb, &capture);
    CHECK(bridge != NULL);

    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_UDP_BIND; m.channel_id = 7;
    m.host = (const unsigned char *)"127.0.0.1"; m.host_length = 9; m.port = 0;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    CHECK(capture.bound_port != 0);
    CHECK(flat_tunnel_udp_bridge_sockets(bridge) == 1);

    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &bind_address) == 0);
    CHECK(flat_udp_socket_bind(&bind_address, &sender, &sender_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", (uint16_t)capture.bound_port, &target) == 0);
    CHECK(flat_udp_socket_send_to(sender, &target, "from-peer", 9) == 9);
    capture.backpressure_once = 1;
    for (i = 0; i < 1000 && flat_tunnel_udp_bridge_pending_bytes(bridge) == 0; ++i) {
        (void)flat_tunnel_udp_bridge_poll(bridge); pause_ms();
    }
    CHECK(flat_tunnel_udp_bridge_pending_bytes(bridge) == 9);
    CHECK(capture.datagrams == 0);
    (void)flat_tunnel_udp_bridge_poll(bridge);
    CHECK(capture.datagrams == 1 && capture.length == 9);
    CHECK(memcmp(capture.data, "from-peer", 9) == 0);
    CHECK(flat_tunnel_udp_bridge_pending_bytes(bridge) == 0);

    /* A poll processes at most one datagram per socket, even after retrying a
     * retained datagram; queued datagrams preserve their individual boundaries. */
    CHECK(flat_udp_socket_send_to(sender, &target, "burst-a", 7) == 7);
    CHECK(flat_udp_socket_send_to(sender, &target, "burst-b", 7) == 7);
    (void)flat_tunnel_udp_bridge_poll(bridge);
    CHECK(capture.datagrams == 2 && capture.length == 7 && memcmp(capture.data, "burst-a", 7) == 0);
    (void)flat_tunnel_udp_bridge_poll(bridge);
    CHECK(capture.datagrams == 3 && capture.length == 7 && memcmp(capture.data, "burst-b", 7) == 0);

    /* Empty UDP datagrams remain valid datagrams, not EOF or missing messages. */
    CHECK(flat_udp_socket_send_to(sender, &target, "", 0) == 0);
    for (i = 0; i < 1000 && capture.datagrams < 4; ++i) { (void)flat_tunnel_udp_bridge_poll(bridge); pause_ms(); }
    CHECK(capture.datagrams == 4 && capture.length == 0);

    /* Oversized native datagrams are consumed but never forwarded partially. */
    {
        unsigned char oversized[2049]; memset(oversized, 0x5c, sizeof oversized);
        CHECK(flat_udp_socket_send_to(sender, &target, oversized, sizeof oversized) == (long)sizeof oversized);
        for (i = 0; i < 1000 && capture.dropped == 0; ++i) { (void)flat_tunnel_udp_bridge_poll(bridge); pause_ms(); }
        CHECK(capture.dropped == 1 && capture.datagrams == 4);
    }

    memset(&m, 0, sizeof m);
    m.type = FLAT_TUNNEL_UDP_DATAGRAM; m.channel_id = 7;
    m.host = (const unsigned char *)"127.0.0.1"; m.host_length = 9;
    m.port = sender_address.port; m.data = (const unsigned char *)"to-peer"; m.data_length = 7;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    for (i = 0; i < 1000; ++i) {
        n = flat_udp_socket_receive_from(sender, received, sizeof received, NULL);
        if (n >= 0) break;
        pause_ms();
    }
    CHECK(n == 7 && memcmp(received, "to-peer", 7) == 0);
    m.data = NULL; m.data_length = 0;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    for (i = 0; i < 1000; ++i) {
        n = flat_udp_socket_receive_from(sender, received, sizeof received, NULL);
        if (n >= 0) break;
        pause_ms();
    }
    CHECK(n == 0);
    m.data = (const unsigned char *)"to-peer"; m.data_length = 7;

    /* DNS is asynchronous, policy checked and pinned to one numeric result.
     * Subsequent datagrams to the same hostname reuse that exact address. */
    m.host = (const unsigned char *)"localhost"; m.host_length = 9;
    m.port = sender_address.port; m.data = (const unsigned char *)"dns-one"; m.data_length = 7;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    n = -1;
    for (i = 0; i < 5000; ++i) {
        (void)flat_tunnel_udp_bridge_poll(bridge);
        n = flat_udp_socket_receive_from(sender, received, sizeof received, NULL);
        if (n >= 0) break;
        pause_ms();
    }
    CHECK(n == 7 && memcmp(received, "dns-one", 7) == 0);
    CHECK(flat_tunnel_udp_bridge_dns_lookups(bridge) == 1);
    m.host = (const unsigned char *)"LOCALHOST."; m.host_length = 10;
    m.data = (const unsigned char *)"dns-pin"; m.data_length = 7;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    n = -1;
    for (i = 0; i < 1000; ++i) {
        n = flat_udp_socket_receive_from(sender, received, sizeof received, NULL);
        if (n >= 0) break;
        pause_ms();
    }
    CHECK(n == 7 && memcmp(received, "dns-pin", 7) == 0);
    CHECK(flat_tunnel_udp_bridge_dns_lookups(bridge) == 1); /* canonical pin reused */
    m.host = (const unsigned char *)"192.0.2.1"; m.host_length = 9;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == -1);
    m.host = (const unsigned char *)"127.0.0.1"; m.host_length = 9;
    m.channel_id = 8;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == -1);

    memset(&m, 0, sizeof m); m.type = FLAT_TUNNEL_UDP_BIND; m.channel_id = 8;
    m.host = (const unsigned char *)"127.0.0.1"; m.host_length = 9; m.port = 0;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    CHECK(flat_tunnel_udp_bridge_sockets(bridge) == 2);
    m.channel_id = 9;
    CHECK(flat_tunnel_udp_bridge_message(bridge, 41, &m) == 0);
    CHECK(flat_tunnel_udp_bridge_sockets(bridge) == 2); /* quota failure returns UDP_BOUND status */
    flat_tunnel_udp_bridge_peer_closed(bridge, 41);
    CHECK(flat_tunnel_udp_bridge_sockets(bridge) == 0);
    flat_tunnel_udp_bridge_destroy(bridge);
    CHECK(flat_udp_socket_close(sender) == 0);
    CHECK(flat_udp_platform_cleanup() == 0);
    flat_tunnel_destination_policy_destroy(policy);
    puts("tunnel-udp-bridge-validated");
    return 0;
}
