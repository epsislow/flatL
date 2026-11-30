#include "flat_tunnel_session.h"

#include <string.h>

int flat_tunnel_constant_time_equal(const unsigned char *left,
                                    size_t left_length,
                                    const unsigned char *right,
                                    size_t right_length) {
    size_t i;
    size_t max_length = left_length > right_length ? left_length : right_length;
    size_t difference = left_length ^ right_length;
    if ((!left && left_length) || (!right && right_length)) return 0;
    for (i = 0; i < max_length; ++i) {
        unsigned char a = i < left_length ? left[i] : 0;
        unsigned char b = i < right_length ? right[i] : 0;
        difference |= (size_t)(a ^ b);
    }
    return difference == 0;
}

static uint16_t read_u16_be(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static FlatTunnelChannel *find_channel(FlatTunnelSession *session,
                                       uint32_t channel_id) {
    size_t i;
    for (i = 0; i < FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++i) {
        if (session->channels[i].id == channel_id &&
            session->channels[i].state != 0)
            return &session->channels[i];
    }
    return NULL;
}

static const FlatTunnelChannel *find_channel_const(
    const FlatTunnelSession *session, uint32_t channel_id) {
    size_t i;
    for (i = 0; i < FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++i) {
        if (session->channels[i].id == channel_id &&
            session->channels[i].state != 0)
            return &session->channels[i];
    }
    return NULL;
}

void flat_tunnel_session_init(FlatTunnelSession *session) {
    if (!session) return;
    memset(session, 0, sizeof *session);
    session->state = FLAT_TUNNEL_SESSION_NEW;
}

FlatTunnelSessionState flat_tunnel_session_state(
    const FlatTunnelSession *session) {
    if (!session) return FLAT_TUNNEL_SESSION_CLOSED;
    return (FlatTunnelSessionState)session->state;
}

int flat_tunnel_session_accept_hello(FlatTunnelSession *session,
                                     const FlatTunnelFrame *frame) {
    uint16_t min_version, max_version;
    if (!session || !frame || frame->type != FLAT_TUNNEL_HELLO ||
        frame->version != FLAT_TUNNEL_PROTOCOL_VERSION ||
        frame->channel_id != FLAT_TUNNEL_CHANNEL_CONTROL ||
        frame->flags != 0 || frame->payload_length != 4 || !frame->payload)
        return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_NEW)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    min_version = read_u16_be(frame->payload);
    max_version = read_u16_be(frame->payload + 2);
    if (min_version == 0 || min_version > max_version ||
        min_version > FLAT_TUNNEL_PROTOCOL_VERSION ||
        max_version < FLAT_TUNNEL_PROTOCOL_VERSION)
        return FLAT_TUNNEL_SESSION_INVALID;
    session->negotiated_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    session->state = FLAT_TUNNEL_SESSION_VERSION_NEGOTIATED;
    return FLAT_TUNNEL_SESSION_OK;
}

int flat_tunnel_session_accept_auth(FlatTunnelSession *session,
                                    const FlatTunnelFrame *frame,
                                    FlatTunnelAuthVerify verify,
                                    void *verify_context) {
    uint16_t token_length;
    int accepted;
    if (!session || !frame || !verify || frame->type != FLAT_TUNNEL_AUTH ||
        frame->version != FLAT_TUNNEL_PROTOCOL_VERSION ||
        frame->channel_id != FLAT_TUNNEL_CHANNEL_CONTROL ||
        frame->flags != 0 || !frame->payload || frame->payload_length < 3)
        return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_VERSION_NEGOTIATED)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    token_length = read_u16_be(frame->payload);
    if (token_length == 0 || token_length > FLAT_TUNNEL_AUTH_TOKEN_MAX ||
        frame->payload_length != (uint32_t)token_length + 2u)
        return FLAT_TUNNEL_SESSION_INVALID;
    accepted = verify(frame->payload + 2, token_length, verify_context);
    if (accepted) {
        session->state = FLAT_TUNNEL_SESSION_AUTHENTICATED;
        return FLAT_TUNNEL_SESSION_OK;
    }
    if (session->auth_attempts < FLAT_TUNNEL_AUTH_ATTEMPTS_MAX)
        ++session->auth_attempts;
    if (session->auth_attempts >= FLAT_TUNNEL_AUTH_ATTEMPTS_MAX)
        session->state = FLAT_TUNNEL_SESSION_CLOSING;
    return FLAT_TUNNEL_SESSION_AUTH_REJECTED;
}

int flat_tunnel_session_begin_close(FlatTunnelSession *session) {
    size_t i;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state == FLAT_TUNNEL_SESSION_CLOSED ||
        session->state == FLAT_TUNNEL_SESSION_CLOSING)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    session->state = FLAT_TUNNEL_SESSION_CLOSING;
    for (i = 0; i < FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++i) {
        if (session->channels[i].state != 0 &&
            session->channels[i].state != FLAT_TUNNEL_CHANNEL_CLOSED)
            session->channels[i].state = FLAT_TUNNEL_CHANNEL_CLOSING;
    }
    return FLAT_TUNNEL_SESSION_OK;
}

int flat_tunnel_session_finish_close(FlatTunnelSession *session) {
    size_t i;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_CLOSING)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    for (i = 0; i < FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++i) {
        if (session->channels[i].state != 0)
            session->channels[i].state = FLAT_TUNNEL_CHANNEL_CLOSED;
    }
    session->active_channels = 0;
    session->state = FLAT_TUNNEL_SESSION_CLOSED;
    return FLAT_TUNNEL_SESSION_OK;
}

int flat_tunnel_session_channel_reserve(FlatTunnelSession *session,
                                        uint32_t channel_id,
                                        FlatTunnelChannelKind kind) {
    size_t i;
    if (!session || channel_id == 0 ||
        (kind != FLAT_TUNNEL_CHANNEL_TCP_PEER &&
         kind != FLAT_TUNNEL_CHANNEL_TCP_LISTENER &&
         kind != FLAT_TUNNEL_CHANNEL_UDP_SOCKET))
        return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_AUTHENTICATED)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    if (channel_id <= session->last_channel_id || find_channel(session, channel_id))
        return FLAT_TUNNEL_SESSION_INVALID;
    if (session->active_channels >= FLAT_TUNNEL_SESSION_MAX_CHANNELS)
        return FLAT_TUNNEL_SESSION_CAPACITY;
    for (i = 0; i < FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++i) {
        if (session->channels[i].state == 0 ||
            session->channels[i].state == FLAT_TUNNEL_CHANNEL_CLOSED) {
            session->channels[i].id = channel_id;
            session->channels[i].kind = (uint8_t)kind;
            session->channels[i].state = FLAT_TUNNEL_CHANNEL_OPENING;
            session->last_channel_id = channel_id;
            ++session->active_channels;
            return FLAT_TUNNEL_SESSION_OK;
        }
    }
    return FLAT_TUNNEL_SESSION_CAPACITY;
}

int flat_tunnel_session_channel_mark_open(FlatTunnelSession *session,
                                          uint32_t channel_id) {
    FlatTunnelChannel *channel;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_AUTHENTICATED)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel = find_channel(session, channel_id);
    if (!channel) return FLAT_TUNNEL_SESSION_NOT_FOUND;
    if (channel->state != FLAT_TUNNEL_CHANNEL_OPENING)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel->state = FLAT_TUNNEL_CHANNEL_OPEN;
    return FLAT_TUNNEL_SESSION_OK;
}

static int channel_shutdown(FlatTunnelSession *session, uint32_t channel_id,
                            int local) {
    FlatTunnelChannel *channel;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_AUTHENTICATED)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel = find_channel(session, channel_id);
    if (!channel) return FLAT_TUNNEL_SESSION_NOT_FOUND;
    if (channel->kind != FLAT_TUNNEL_CHANNEL_TCP_PEER)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    if (channel->state == FLAT_TUNNEL_CHANNEL_OPEN) {
        channel->state = local ? FLAT_TUNNEL_CHANNEL_HALF_CLOSED_LOCAL
                               : FLAT_TUNNEL_CHANNEL_HALF_CLOSED_REMOTE;
        return FLAT_TUNNEL_SESSION_OK;
    }
    if ((local && channel->state == FLAT_TUNNEL_CHANNEL_HALF_CLOSED_REMOTE) ||
        (!local && channel->state == FLAT_TUNNEL_CHANNEL_HALF_CLOSED_LOCAL)) {
        channel->state = FLAT_TUNNEL_CHANNEL_CLOSING;
        return FLAT_TUNNEL_SESSION_OK;
    }
    return FLAT_TUNNEL_SESSION_STATE_ERROR;
}

int flat_tunnel_session_channel_shutdown_write(FlatTunnelSession *session,
                                               uint32_t channel_id) {
    return channel_shutdown(session, channel_id, 1);
}

int flat_tunnel_session_channel_remote_shutdown(FlatTunnelSession *session,
                                                 uint32_t channel_id) {
    return channel_shutdown(session, channel_id, 0);
}

int flat_tunnel_session_channel_begin_close(FlatTunnelSession *session,
                                            uint32_t channel_id) {
    FlatTunnelChannel *channel;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    if (session->state != FLAT_TUNNEL_SESSION_AUTHENTICATED)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel = find_channel(session, channel_id);
    if (!channel) return FLAT_TUNNEL_SESSION_NOT_FOUND;
    if (channel->state == FLAT_TUNNEL_CHANNEL_CLOSED ||
        channel->state == FLAT_TUNNEL_CHANNEL_CLOSING)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel->state = FLAT_TUNNEL_CHANNEL_CLOSING;
    return FLAT_TUNNEL_SESSION_OK;
}

int flat_tunnel_session_channel_finish_close(FlatTunnelSession *session,
                                             uint32_t channel_id) {
    FlatTunnelChannel *channel;
    if (!session) return FLAT_TUNNEL_SESSION_INVALID;
    channel = find_channel(session, channel_id);
    if (!channel) return FLAT_TUNNEL_SESSION_NOT_FOUND;
    if (channel->state != FLAT_TUNNEL_CHANNEL_CLOSING)
        return FLAT_TUNNEL_SESSION_STATE_ERROR;
    channel->state = FLAT_TUNNEL_CHANNEL_CLOSED;
    if (session->active_channels) --session->active_channels;
    return FLAT_TUNNEL_SESSION_OK;
}

int flat_tunnel_session_channel_get(const FlatTunnelSession *session,
                                    uint32_t channel_id,
                                    FlatTunnelChannel *out_channel) {
    const FlatTunnelChannel *channel;
    if (!session || !out_channel || channel_id == 0)
        return FLAT_TUNNEL_SESSION_INVALID;
    channel = find_channel_const(session, channel_id);
    if (!channel) return FLAT_TUNNEL_SESSION_NOT_FOUND;
    *out_channel = *channel;
    return FLAT_TUNNEL_SESSION_OK;
}
