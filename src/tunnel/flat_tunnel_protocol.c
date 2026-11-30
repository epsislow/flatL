#include "flat_tunnel_protocol.h"

#include <string.h>

static const unsigned char flat_tunnel_magic[4] = { 'F', 'L', 'T', '1' };

static void write_u16_be(unsigned char *p, uint16_t value) {
    p[0] = (unsigned char)(value >> 8);
    p[1] = (unsigned char)value;
}
static void write_u32_be(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)(value >> 24);
    p[1] = (unsigned char)(value >> 16);
    p[2] = (unsigned char)(value >> 8);
    p[3] = (unsigned char)value;
}
static uint16_t read_u16_be(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}
static uint32_t read_u32_be(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int flat_tunnel_frame_type_valid(uint8_t type) {
    switch (type) {
        case FLAT_TUNNEL_HELLO: case FLAT_TUNNEL_HELLO_ACK:
        case FLAT_TUNNEL_AUTH: case FLAT_TUNNEL_AUTH_OK:
        case FLAT_TUNNEL_AUTH_ERROR:
        case FLAT_TUNNEL_PING: case FLAT_TUNNEL_PONG:
        case FLAT_TUNNEL_TCP_OPEN: case FLAT_TUNNEL_TCP_OPENED:
        case FLAT_TUNNEL_TCP_DATA: case FLAT_TUNNEL_TCP_SHUTDOWN_WRITE:
        case FLAT_TUNNEL_TCP_CLOSE: case FLAT_TUNNEL_TCP_LISTEN:
        case FLAT_TUNNEL_TCP_LISTENED: case FLAT_TUNNEL_TCP_ACCEPTED:
        case FLAT_TUNNEL_TCP_STOP_LISTENER: case FLAT_TUNNEL_UDP_BIND:
        case FLAT_TUNNEL_UDP_BOUND: case FLAT_TUNNEL_UDP_DATAGRAM:
        case FLAT_TUNNEL_UDP_CLOSE: case FLAT_TUNNEL_WINDOW_UPDATE:
        case FLAT_TUNNEL_ERROR:
            return 1;
        default:
            return 0;
    }
}

int flat_tunnel_frame_encode(const FlatTunnelFrame *frame,
                             unsigned char *output, size_t output_capacity,
                             size_t *out_length) {
    size_t total;
    if (out_length) *out_length = 0;
    if (!frame || !output || !out_length ||
        frame->version != FLAT_TUNNEL_PROTOCOL_VERSION ||
        !flat_tunnel_frame_type_valid(frame->type) || frame->flags != 0 ||
        frame->payload_length > FLAT_TUNNEL_MAX_PAYLOAD ||
        (frame->payload_length && !frame->payload)) return -1;
    total = FLAT_TUNNEL_HEADER_SIZE + (size_t)frame->payload_length;
    if (output_capacity < total) return -1;
    memcpy(output, flat_tunnel_magic, sizeof flat_tunnel_magic);
    output[4] = frame->version;
    output[5] = frame->type;
    write_u16_be(output + 6, frame->flags);
    write_u32_be(output + 8, frame->channel_id);
    write_u32_be(output + 12, frame->payload_length);
    if (frame->payload_length)
        memcpy(output + FLAT_TUNNEL_HEADER_SIZE, frame->payload,
               frame->payload_length);
    *out_length = total;
    return 0;
}

int flat_tunnel_frame_decode(const unsigned char *input, size_t input_length,
                             FlatTunnelFrame *out_frame) {
    uint32_t payload_length;
    size_t expected;
    if (out_frame) memset(out_frame, 0, sizeof *out_frame);
    if (!input || !out_frame || input_length < FLAT_TUNNEL_HEADER_SIZE) return -1;
    if (memcmp(input, flat_tunnel_magic, sizeof flat_tunnel_magic) != 0 ||
        input[4] != FLAT_TUNNEL_PROTOCOL_VERSION ||
        !flat_tunnel_frame_type_valid(input[5]) || read_u16_be(input + 6) != 0)
        return -1;
    payload_length = read_u32_be(input + 12);
    if (payload_length > FLAT_TUNNEL_MAX_PAYLOAD) return -1;
    expected = FLAT_TUNNEL_HEADER_SIZE + (size_t)payload_length;
    if (expected != input_length) return -1;
    out_frame->version = input[4];
    out_frame->type = input[5];
    out_frame->flags = read_u16_be(input + 6);
    out_frame->channel_id = read_u32_be(input + 8);
    out_frame->payload_length = payload_length;
    out_frame->payload = payload_length ? input + FLAT_TUNNEL_HEADER_SIZE : NULL;
    return 0;
}
