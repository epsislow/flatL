#ifndef FLAT_TUNNEL_SESSION_H
#define FLAT_TUNNEL_SESSION_H

#include "flat_tunnel_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FLAT_TUNNEL_SESSION_MAX_CHANNELS 256u
#define FLAT_TUNNEL_AUTH_TOKEN_MAX 256u
#define FLAT_TUNNEL_AUTH_ATTEMPTS_MAX 3u

typedef enum FlatTunnelSessionState {
    FLAT_TUNNEL_SESSION_NEW = 0,
    FLAT_TUNNEL_SESSION_VERSION_NEGOTIATED = 1,
    FLAT_TUNNEL_SESSION_AUTHENTICATED = 2,
    FLAT_TUNNEL_SESSION_CLOSING = 3,
    FLAT_TUNNEL_SESSION_CLOSED = 4
} FlatTunnelSessionState;

typedef enum FlatTunnelChannelKind {
    FLAT_TUNNEL_CHANNEL_TCP_PEER = 1,
    FLAT_TUNNEL_CHANNEL_TCP_LISTENER = 2,
    FLAT_TUNNEL_CHANNEL_UDP_SOCKET = 3
} FlatTunnelChannelKind;

typedef enum FlatTunnelChannelState {
    FLAT_TUNNEL_CHANNEL_OPENING = 1,
    FLAT_TUNNEL_CHANNEL_OPEN = 2,
    FLAT_TUNNEL_CHANNEL_HALF_CLOSED_LOCAL = 3,
    FLAT_TUNNEL_CHANNEL_HALF_CLOSED_REMOTE = 4,
    FLAT_TUNNEL_CHANNEL_CLOSING = 5,
    FLAT_TUNNEL_CHANNEL_CLOSED = 6
} FlatTunnelChannelState;

typedef enum FlatTunnelSessionResult {
    FLAT_TUNNEL_SESSION_OK = 0,
    FLAT_TUNNEL_SESSION_INVALID = -1,
    FLAT_TUNNEL_SESSION_STATE_ERROR = -2,
    FLAT_TUNNEL_SESSION_AUTH_REJECTED = -3,
    FLAT_TUNNEL_SESSION_CAPACITY = -4,
    FLAT_TUNNEL_SESSION_NOT_FOUND = -5
} FlatTunnelSessionResult;

typedef int (*FlatTunnelAuthVerify)(const unsigned char *token,
                                    size_t token_length, void *context);

/* Compare credential byte strings without an early exit on content mismatch.
 * Length is public protocol metadata; invalid non-empty NULL inputs fail. */
int flat_tunnel_constant_time_equal(const unsigned char *left,
                                    size_t left_length,
                                    const unsigned char *right,
                                    size_t right_length);

typedef struct FlatTunnelChannel {
    uint32_t id;
    uint8_t kind;
    uint8_t state;
} FlatTunnelChannel;

typedef struct FlatTunnelSession {
    uint8_t state;
    uint8_t auth_attempts;
    uint16_t negotiated_version;
    uint32_t last_channel_id;
    uint16_t active_channels;
    FlatTunnelChannel channels[FLAT_TUNNEL_SESSION_MAX_CHANNELS];
} FlatTunnelSession;

/* A session is owned by one serialized gateway connection/event loop. These
 * functions are not internally synchronized and must not be called concurrently. */
void flat_tunnel_session_init(FlatTunnelSession *session);
FlatTunnelSessionState flat_tunnel_session_state(const FlatTunnelSession *session);

/* Client HELLO payload: min_version:u16, max_version:u16, both big-endian.
 * Only version 1 is currently supported. */
int flat_tunnel_session_accept_hello(FlatTunnelSession *session,
                                     const FlatTunnelFrame *frame);

/* AUTH payload: token_length:u16 followed by exactly token_length bytes.
 * The verifier is supplied by the gateway; secrets are never retained. */
int flat_tunnel_session_accept_auth(FlatTunnelSession *session,
                                    const FlatTunnelFrame *frame,
                                    FlatTunnelAuthVerify verify,
                                    void *verify_context);

int flat_tunnel_session_begin_close(FlatTunnelSession *session);
int flat_tunnel_session_finish_close(FlatTunnelSession *session);

/* Channel IDs must be nonzero and strictly increasing for the lifetime of a
 * session. Closed slots may be reused internally, but IDs are never reused. */
int flat_tunnel_session_channel_reserve(FlatTunnelSession *session,
                                        uint32_t channel_id,
                                        FlatTunnelChannelKind kind);
int flat_tunnel_session_channel_mark_open(FlatTunnelSession *session,
                                          uint32_t channel_id);
int flat_tunnel_session_channel_shutdown_write(FlatTunnelSession *session,
                                               uint32_t channel_id);
int flat_tunnel_session_channel_remote_shutdown(FlatTunnelSession *session,
                                                 uint32_t channel_id);
int flat_tunnel_session_channel_begin_close(FlatTunnelSession *session,
                                            uint32_t channel_id);
int flat_tunnel_session_channel_finish_close(FlatTunnelSession *session,
                                             uint32_t channel_id);
int flat_tunnel_session_channel_get(const FlatTunnelSession *session,
                                    uint32_t channel_id,
                                    FlatTunnelChannel *out_channel);

#ifdef __cplusplus
}
#endif
#endif
