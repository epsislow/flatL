#include "flat_tunnel_session.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

static int verify_token(const unsigned char *token, size_t length, void *context) {
    const char *expected = (const char *)context;
    size_t expected_length = strlen(expected);
    return flat_tunnel_constant_time_equal(token, length,
                                          (const unsigned char *)expected,
                                          expected_length);
}

static int authenticate(FlatTunnelSession *session) {
    const unsigned char hello_payload[] = { 0, 1, 0, 1 };
    const unsigned char auth_payload[] = { 0, 6, 's', 'e', 'c', 'r', 'e', 't' };
    FlatTunnelFrame frame;
    memset(&frame, 0, sizeof frame);
    frame.version = FLAT_TUNNEL_PROTOCOL_VERSION;
    frame.type = FLAT_TUNNEL_HELLO;
    frame.payload = hello_payload;
    frame.payload_length = sizeof hello_payload;
    if (flat_tunnel_session_accept_hello(session, &frame) != FLAT_TUNNEL_SESSION_OK)
        return 0;
    frame.type = FLAT_TUNNEL_AUTH;
    frame.payload = auth_payload;
    frame.payload_length = sizeof auth_payload;
    return flat_tunnel_session_accept_auth(session, &frame, verify_token,
                                           (void *)"secret") == FLAT_TUNNEL_SESSION_OK;
}

static int test_handshake(void) {
    FlatTunnelSession session;
    FlatTunnelFrame frame;
    const unsigned char hello[] = { 0, 1, 0, 1 };
    const unsigned char bad_hello[] = { 0, 2, 0, 3 };
    const unsigned char auth[] = { 0, 6, 's', 'e', 'c', 'r', 'e', 't' };
    flat_tunnel_session_init(&session);
    memset(&frame, 0, sizeof frame);
    frame.version = 1; frame.type = FLAT_TUNNEL_HELLO;
    frame.payload = bad_hello; frame.payload_length = sizeof bad_hello;
    CHECK(flat_tunnel_session_accept_hello(&session, &frame) == FLAT_TUNNEL_SESSION_INVALID);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_NEW);
    frame.payload = hello; frame.payload_length = sizeof hello;
    CHECK(flat_tunnel_session_accept_hello(&session, &frame) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_VERSION_NEGOTIATED);
    CHECK(flat_tunnel_session_accept_hello(&session, &frame) == FLAT_TUNNEL_SESSION_STATE_ERROR);
    frame.type = FLAT_TUNNEL_AUTH; frame.payload = auth; frame.payload_length = sizeof auth;
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_AUTHENTICATED);
    CHECK(session.negotiated_version == 1);
    return 0;
}

static int test_auth_rejection_and_lockout(void) {
    FlatTunnelSession session;
    FlatTunnelFrame frame;
    const unsigned char hello[] = { 0, 1, 0, 1 };
    const unsigned char wrong[] = { 0, 3, 'b', 'a', 'd' };
    flat_tunnel_session_init(&session);
    memset(&frame, 0, sizeof frame);
    frame.version = 1; frame.type = FLAT_TUNNEL_HELLO;
    frame.payload = hello; frame.payload_length = sizeof hello;
    CHECK(flat_tunnel_session_accept_hello(&session, &frame) == FLAT_TUNNEL_SESSION_OK);
    frame.type = FLAT_TUNNEL_AUTH; frame.payload = wrong; frame.payload_length = sizeof wrong;
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_AUTH_REJECTED);
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_AUTH_REJECTED);
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_AUTH_REJECTED);
    CHECK(session.auth_attempts == FLAT_TUNNEL_AUTH_ATTEMPTS_MAX);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_CLOSING);
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_STATE_ERROR);
    CHECK(flat_tunnel_session_finish_close(&session) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_CLOSED);
    return 0;
}

static int test_constant_time_compare_contract(void) {
    const unsigned char a[] = { 's', 'e', 'c', 'r', 'e', 't' };
    const unsigned char b[] = { 's', 'e', 'c', 'r', 'e', 't' };
    const unsigned char c[] = { 's', 'e', 'c', 'r', 'e', 'u' };
    CHECK(flat_tunnel_constant_time_equal(a, sizeof a, b, sizeof b));
    CHECK(!flat_tunnel_constant_time_equal(a, sizeof a, c, sizeof c));
    CHECK(!flat_tunnel_constant_time_equal(a, sizeof a, b, sizeof b - 1));
    CHECK(!flat_tunnel_constant_time_equal(NULL, 1, b, sizeof b));
    CHECK(flat_tunnel_constant_time_equal(NULL, 0, NULL, 0));
    return 0;
}

static int test_auth_payload_validation(void) {
    FlatTunnelSession session;
    FlatTunnelFrame frame;
    const unsigned char hello[] = { 0, 1, 0, 1 };
    const unsigned char truncated[] = { 0, 5, 'x' };
    flat_tunnel_session_init(&session);
    memset(&frame, 0, sizeof frame);
    frame.version = 1; frame.type = FLAT_TUNNEL_HELLO;
    frame.payload = hello; frame.payload_length = sizeof hello;
    CHECK(flat_tunnel_session_accept_hello(&session, &frame) == FLAT_TUNNEL_SESSION_OK);
    frame.type = FLAT_TUNNEL_AUTH; frame.payload = truncated;
    frame.payload_length = sizeof truncated;
    CHECK(flat_tunnel_session_accept_auth(&session, &frame, verify_token,
                                          (void *)"secret") == FLAT_TUNNEL_SESSION_INVALID);
    CHECK(session.auth_attempts == 0);
    return 0;
}

static int test_tcp_channel_lifecycle(void) {
    FlatTunnelSession session;
    FlatTunnelChannel channel;
    flat_tunnel_session_init(&session);
    CHECK(authenticate(&session));
    CHECK(flat_tunnel_session_channel_reserve(&session, 1,
          FLAT_TUNNEL_CHANNEL_TCP_PEER) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_mark_open(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_shutdown_write(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_get(&session, 1, &channel) == FLAT_TUNNEL_SESSION_OK);
    CHECK(channel.state == FLAT_TUNNEL_CHANNEL_HALF_CLOSED_LOCAL);
    CHECK(flat_tunnel_session_channel_remote_shutdown(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_get(&session, 1, &channel) == FLAT_TUNNEL_SESSION_OK);
    CHECK(channel.state == FLAT_TUNNEL_CHANNEL_CLOSING);
    CHECK(flat_tunnel_session_channel_finish_close(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(session.active_channels == 0);
    CHECK(flat_tunnel_session_channel_get(&session, 1, &channel) == FLAT_TUNNEL_SESSION_OK);
    CHECK(channel.state == FLAT_TUNNEL_CHANNEL_CLOSED);
    CHECK(flat_tunnel_session_channel_reserve(&session, 1,
          FLAT_TUNNEL_CHANNEL_TCP_PEER) == FLAT_TUNNEL_SESSION_INVALID);
    CHECK(flat_tunnel_session_channel_reserve(&session, 2,
          FLAT_TUNNEL_CHANNEL_TCP_PEER) == FLAT_TUNNEL_SESSION_OK);
    return 0;
}

static int test_udp_and_listener_close(void) {
    FlatTunnelSession session;
    FlatTunnelChannel channel;
    flat_tunnel_session_init(&session);
    CHECK(authenticate(&session));
    CHECK(flat_tunnel_session_channel_reserve(&session, 3,
          FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_mark_open(&session, 3) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_shutdown_write(&session, 3) == FLAT_TUNNEL_SESSION_STATE_ERROR);
    CHECK(flat_tunnel_session_channel_begin_close(&session, 3) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_finish_close(&session, 3) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_reserve(&session, 4,
          FLAT_TUNNEL_CHANNEL_TCP_LISTENER) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_mark_open(&session, 4) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_begin_close(&session, 4) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_finish_close(&session, 4) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_get(&session, 99, &channel) == FLAT_TUNNEL_SESSION_NOT_FOUND);
    return 0;
}

static int test_channel_capacity_and_monotonic_ids(void) {
    FlatTunnelSession session;
    uint32_t id;
    flat_tunnel_session_init(&session);
    CHECK(authenticate(&session));
    for (id = 1; id <= FLAT_TUNNEL_SESSION_MAX_CHANNELS; ++id) {
        CHECK(flat_tunnel_session_channel_reserve(&session, id,
              FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_OK);
    }
    CHECK(session.active_channels == FLAT_TUNNEL_SESSION_MAX_CHANNELS);
    CHECK(flat_tunnel_session_channel_reserve(&session, id,
          FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_CAPACITY);
    CHECK(flat_tunnel_session_channel_begin_close(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_finish_close(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_reserve(&session, id,
          FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_reserve(&session, id,
          FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_INVALID);
    return 0;
}

static int test_session_close_invalidates_channels(void) {
    FlatTunnelSession session;
    FlatTunnelChannel channel;
    flat_tunnel_session_init(&session);
    CHECK(authenticate(&session));
    CHECK(flat_tunnel_session_channel_reserve(&session, 1,
          FLAT_TUNNEL_CHANNEL_TCP_PEER) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_channel_mark_open(&session, 1) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_begin_close(&session) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_CLOSING);
    CHECK(flat_tunnel_session_channel_get(&session, 1, &channel) == FLAT_TUNNEL_SESSION_OK);
    CHECK(channel.state == FLAT_TUNNEL_CHANNEL_CLOSING);
    CHECK(flat_tunnel_session_channel_reserve(&session, 2,
          FLAT_TUNNEL_CHANNEL_UDP_SOCKET) == FLAT_TUNNEL_SESSION_STATE_ERROR);
    CHECK(flat_tunnel_session_finish_close(&session) == FLAT_TUNNEL_SESSION_OK);
    CHECK(flat_tunnel_session_state(&session) == FLAT_TUNNEL_SESSION_CLOSED);
    CHECK(session.active_channels == 0);
    CHECK(flat_tunnel_session_channel_get(&session, 1, &channel) == FLAT_TUNNEL_SESSION_OK);
    CHECK(channel.state == FLAT_TUNNEL_CHANNEL_CLOSED);
    return 0;
}

int main(void) {
    CHECK(test_handshake() == 0);
    CHECK(test_auth_rejection_and_lockout() == 0);
    CHECK(test_auth_payload_validation() == 0);
    CHECK(test_constant_time_compare_contract() == 0);
    CHECK(test_tcp_channel_lifecycle() == 0);
    CHECK(test_udp_and_listener_close() == 0);
    CHECK(test_channel_capacity_and_monotonic_ids() == 0);
    CHECK(test_session_close_invalidates_channels() == 0);
    puts("tunnel-session-state-ok");
    return 0;
}
