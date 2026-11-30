#include "flat_tunnel_messages.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int round_trip(FlatTunnelMessage *in, FlatTunnelMessage *out) {
    unsigned char wire[FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_MAX_PAYLOAD];
    FlatTunnelFrame frame;
    size_t wire_length = 0;
    CHECK(flat_tunnel_message_encode(in, wire, sizeof wire, &wire_length) == 0);
    CHECK(flat_tunnel_frame_decode(wire, wire_length, &frame) == 0);
    CHECK(flat_tunnel_message_decode(&frame, out) == 0);
    CHECK(out->type == in->type && out->channel_id == in->channel_id);
    return 0;
}

static int test_control(void) {
    FlatTunnelMessage in, out;
    const unsigned char token[] = { 's', 0, 'e', 'c' };
    const unsigned char error[] = "denied";
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_HELLO;
    in.min_version = 1; in.max_version = 1;
    CHECK(round_trip(&in, &out) == 0);
    CHECK(out.min_version == 1 && out.max_version == 1);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_AUTH;
    in.data = token; in.data_length = sizeof token;
    CHECK(round_trip(&in, &out) == 0);
    CHECK(out.data_length == sizeof token && memcmp(out.data, token, sizeof token) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_AUTH_OK;
    CHECK(round_trip(&in, &out) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_AUTH_ERROR;
    in.status = 7; in.error = error; in.error_length = sizeof error - 1;
    CHECK(round_trip(&in, &out) == 0);
    CHECK(out.status == 7 && out.error_length == sizeof error - 1);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_PING;
    in.nonce = UINT64_C(0x1020304050607080);
    CHECK(round_trip(&in, &out) == 0 && out.nonce == in.nonce);
    in.type = FLAT_TUNNEL_PONG;
    CHECK(round_trip(&in, &out) == 0 && out.nonce == in.nonce);
    return 0;
}

static int test_tcp(void) {
    FlatTunnelMessage in, out;
    const unsigned char host[] = "example.test";
    const unsigned char bytes[] = { 0, 1, 0xff, 2 };
    const unsigned char error[] = "refused";
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_OPEN;
    in.channel_id = 1; in.host = host; in.host_length = sizeof host - 1; in.port = 443;
    CHECK(round_trip(&in, &out) == 0 && out.port == 443 && out.host_length == sizeof host - 1);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_OPENED;
    in.channel_id = 1; in.port = 40000;
    CHECK(round_trip(&in, &out) == 0 && out.status == 0 && out.port == 40000);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_DATA;
    in.channel_id = 1; in.data = bytes; in.data_length = sizeof bytes;
    CHECK(round_trip(&in, &out) == 0 && out.data_length == sizeof bytes);
    CHECK(memcmp(out.data, bytes, sizeof bytes) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_SHUTDOWN_WRITE; in.channel_id = 1;
    CHECK(round_trip(&in, &out) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_CLOSE; in.channel_id = 1;
    CHECK(round_trip(&in, &out) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_LISTEN;
    in.channel_id = 2; in.port = 0; in.backlog = 16;
    CHECK(round_trip(&in, &out) == 0 && out.host_length == 0 && out.backlog == 16);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_LISTENED;
    in.channel_id = 2; in.port = 39001;
    CHECK(round_trip(&in, &out) == 0 && out.port == 39001);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_ACCEPTED;
    in.channel_id = 2; in.related_channel_id = 3; in.host = host;
    in.host_length = sizeof host - 1; in.port = 50123;
    CHECK(round_trip(&in, &out) == 0 && out.related_channel_id == 3 && out.port == 50123);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_STOP_LISTENER; in.channel_id = 2;
    CHECK(round_trip(&in, &out) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_OPENED;
    in.channel_id = 4; in.status = 2; in.error = error; in.error_length = sizeof error - 1;
    CHECK(round_trip(&in, &out) == 0 && out.status == 2 && out.port == 0);
    return 0;
}

static int test_udp_and_flow_control(void) {
    FlatTunnelMessage in, out;
    const unsigned char host[] = "192.0.2.10";
    const unsigned char datagram[] = { 0, 0xff, 0x7f };
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_UDP_BIND;
    in.channel_id = 10; in.port = 0;
    CHECK(round_trip(&in, &out) == 0 && out.port == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_UDP_BOUND;
    in.channel_id = 10; in.port = 53000;
    CHECK(round_trip(&in, &out) == 0 && out.port == 53000);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_UDP_DATAGRAM;
    in.channel_id = 10; in.host = host; in.host_length = sizeof host - 1;
    in.port = 53001; in.data = datagram; in.data_length = sizeof datagram;
    CHECK(round_trip(&in, &out) == 0 && out.data_length == sizeof datagram);
    CHECK(memcmp(out.data, datagram, sizeof datagram) == 0);
    in.data = NULL; in.data_length = 0;
    CHECK(round_trip(&in, &out) == 0 && out.data_length == 0 && out.data == NULL);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_UDP_CLOSE; in.channel_id = 10;
    CHECK(round_trip(&in, &out) == 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_WINDOW_UPDATE;
    in.channel_id = 10; in.credit = 4096;
    CHECK(round_trip(&in, &out) == 0 && out.credit == 4096);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_ERROR;
    in.status = 9; in.error = (const unsigned char *)"policy"; in.error_length = 6;
    CHECK(round_trip(&in, &out) == 0 && out.status == 9);
    return 0;
}


static int test_udp_maximum_datagram(void) {
    static unsigned char bytes[FLAT_TUNNEL_UDP_DATAGRAM_MAX];
    static unsigned char wire[FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_UDP_DATAGRAM_MAX + 261u];
    const unsigned char host[] = "198.51.100.24";
    FlatTunnelMessage in, out;
    FlatTunnelFrame frame;
    size_t wire_length = 0;
    size_t i;
    for (i = 0; i < sizeof bytes; ++i) bytes[i] = (unsigned char)(i * 31u);
    memset(&in, 0, sizeof in);
    in.type = FLAT_TUNNEL_UDP_DATAGRAM;
    in.channel_id = 99;
    in.host = host;
    in.host_length = sizeof host - 1;
    in.port = 65535;
    in.data = bytes;
    in.data_length = sizeof bytes;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &wire_length) == 0);
    CHECK(flat_tunnel_frame_decode(wire, wire_length, &frame) == 0);
    CHECK(flat_tunnel_message_decode(&frame, &out) == 0);
    CHECK(out.data_length == sizeof bytes);
    CHECK(memcmp(out.data, bytes, sizeof bytes) == 0);
    return 0;
}

static int test_rejections(void) {
    unsigned char wire[128]; size_t length;
    FlatTunnelMessage in, out; FlatTunnelFrame frame;
    const unsigned char bad_host[] = { 'b', 0, 'd' };
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_OPEN;
    in.channel_id = 1; in.host = bad_host; in.host_length = sizeof bad_host; in.port = 80;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    in.host = (const unsigned char *)"bad/host"; in.host_length = 8; in.channel_id = 1;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    in.host = (const unsigned char *)"host"; in.host_length = 4; in.channel_id = 0;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    in.channel_id = 1; in.port = 0;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    in.type = FLAT_TUNNEL_TCP_DATA; in.data = NULL; in.data_length = 0;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_OPENED;
    in.channel_id = 1; in.status = 4; in.port = 1234;
    in.error = (const unsigned char *)"failed"; in.error_length = 6;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_HELLO;
    in.min_version = 2; in.max_version = 1;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_TCP_ACCEPTED;
    in.channel_id = 5; in.related_channel_id = 5;
    in.host = (const unsigned char *)"peer"; in.host_length = 4; in.port = 80;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_WINDOW_UPDATE; in.credit = 0;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&in, 0, sizeof in); in.type = FLAT_TUNNEL_UDP_DATAGRAM;
    in.channel_id = 2; in.host = (const unsigned char *)"peer"; in.host_length = 4;
    in.port = 9; in.data_length = FLAT_TUNNEL_UDP_DATAGRAM_MAX + 1u;
    CHECK(flat_tunnel_message_encode(&in, wire, sizeof wire, &length) != 0);
    memset(&frame, 0, sizeof frame); frame.version = FLAT_TUNNEL_PROTOCOL_VERSION;
    frame.type = FLAT_TUNNEL_TCP_CLOSE; frame.channel_id = 1;
    frame.payload = (const unsigned char *)"x"; frame.payload_length = 1;
    CHECK(flat_tunnel_message_decode(&frame, &out) != 0);
    frame.type = FLAT_TUNNEL_TCP_OPEN; frame.channel_id = 1;
    frame.payload = (const unsigned char *)"\0\0\0\0"; frame.payload_length = 4;
    CHECK(flat_tunnel_message_decode(&frame, &out) != 0);
    frame.type = FLAT_TUNNEL_TCP_DATA;
    frame.payload = (const unsigned char *)"x";
    frame.payload_length = FLAT_TUNNEL_MAX_PAYLOAD + 1u;
    CHECK(flat_tunnel_message_decode(&frame, &out) != 0);
    return 0;
}

int main(void) {
    CHECK(test_control() == 0);
    CHECK(test_tcp() == 0);
    CHECK(test_udp_and_flow_control() == 0);
    CHECK(test_udp_maximum_datagram() == 0);
    CHECK(test_rejections() == 0);
    puts("tunnel-message-payloads-ok");
    return 0;
}
