#ifndef FLAT_TUNNEL_PROTOCOL_H
#define FLAT_TUNNEL_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLAT_TUNNEL_PROTOCOL_VERSION 1u
#define FLAT_TUNNEL_HEADER_SIZE 16u
#define FLAT_TUNNEL_MAX_PAYLOAD (1024u * 1024u)
#define FLAT_TUNNEL_CHANNEL_CONTROL 0u

typedef enum FlatTunnelFrameType {
    FLAT_TUNNEL_HELLO = 1,
    FLAT_TUNNEL_AUTH = 2,
    FLAT_TUNNEL_AUTH_OK = 3,
    FLAT_TUNNEL_AUTH_ERROR = 4,
    FLAT_TUNNEL_PING = 5,
    FLAT_TUNNEL_PONG = 6,
    FLAT_TUNNEL_HELLO_ACK = 7,
    FLAT_TUNNEL_TCP_OPEN = 16,
    FLAT_TUNNEL_TCP_OPENED = 17,
    FLAT_TUNNEL_TCP_DATA = 18,
    FLAT_TUNNEL_TCP_SHUTDOWN_WRITE = 19,
    FLAT_TUNNEL_TCP_CLOSE = 20,
    FLAT_TUNNEL_TCP_LISTEN = 21,
    FLAT_TUNNEL_TCP_LISTENED = 22,
    FLAT_TUNNEL_TCP_ACCEPTED = 23,
    FLAT_TUNNEL_TCP_STOP_LISTENER = 24,
    FLAT_TUNNEL_UDP_BIND = 32,
    FLAT_TUNNEL_UDP_BOUND = 33,
    FLAT_TUNNEL_UDP_DATAGRAM = 34,
    FLAT_TUNNEL_UDP_CLOSE = 35,
    FLAT_TUNNEL_WINDOW_UPDATE = 48,
    FLAT_TUNNEL_ERROR = 49
} FlatTunnelFrameType;

typedef struct FlatTunnelFrame {
    uint8_t version;
    uint8_t type;
    uint16_t flags;
    uint32_t channel_id;
    const unsigned char *payload;
    uint32_t payload_length;
} FlatTunnelFrame;

/* Encode one complete frame. Returns 0 on success, -1 on invalid input or
 * insufficient output capacity. The caller owns the output buffer. */
int flat_tunnel_frame_encode(const FlatTunnelFrame *frame,
                             unsigned char *output, size_t output_capacity,
                             size_t *out_length);

/* Decode exactly one complete frame; trailing bytes are rejected. The payload
 * is borrowed from input and remains valid while input remains valid. */
int flat_tunnel_frame_decode(const unsigned char *input, size_t input_length,
                             FlatTunnelFrame *out_frame);
int flat_tunnel_frame_type_valid(uint8_t type);

#ifdef __cplusplus
}
#endif
#endif
