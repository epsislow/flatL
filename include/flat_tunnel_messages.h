#ifndef FLAT_TUNNEL_MESSAGES_H
#define FLAT_TUNNEL_MESSAGES_H

#include "flat_tunnel_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FLAT_TUNNEL_HOST_MAX 255u
#define FLAT_TUNNEL_ERROR_MAX 1024u
#define FLAT_TUNNEL_UDP_DATAGRAM_MAX 65507u

typedef struct FlatTunnelMessage {
    uint8_t type;
    uint32_t channel_id;
    /* HELLO */
    uint16_t min_version;
    uint16_t max_version;
    /* HELLO_ACK */
    uint16_t selected_version;
    /* AUTH, TCP_DATA and UDP_DATAGRAM */
    const unsigned char *data;
    uint32_t data_length;
    /* TCP_OPEN, TCP_LISTEN and UDP_BIND */
    const unsigned char *host;
    uint16_t host_length;
    uint16_t port;
    uint16_t backlog;
    /* OPENED, LISTENED and BOUND results; ERROR/AUTH_ERROR code */
    uint16_t status;
    uint16_t error_length;
    const unsigned char *error;
    /* TCP_ACCEPTED */
    uint32_t related_channel_id;
    /* WINDOW_UPDATE and PING/PONG */
    uint32_t credit;
    uint64_t nonce;
} FlatTunnelMessage;

/* Encode/decode operation-specific FLT1 payloads. Decode returns borrowed
 * pointers into frame->payload. Encode writes directly to caller storage.
 * Both functions validate channel IDs, exact payload sizes, host syntax and
 * operation-specific limits before returning success. */
int flat_tunnel_message_encode(const FlatTunnelMessage *message,
                               unsigned char *output, size_t output_capacity,
                               size_t *out_length);
int flat_tunnel_message_decode(const FlatTunnelFrame *frame,
                               FlatTunnelMessage *out_message);

#ifdef __cplusplus
}
#endif
#endif
